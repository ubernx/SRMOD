// Standalone unit test for StrafeModel.h (not part of any vcxproj).
// Build and run from xr_3da/tests:
//   cl /nologo /EHsc /W3 strafe_model_test.cpp /Fe:strafe_model_test.exe && strafe_model_test.exe
// The jump emulation below replays the engine's tick order of spec section 3.1 (the strafebot runs first,
// g_cl_CheckControls rotates the keys with the r_model_yaw of the previous tick, g_cl_Orientate writes
// r_model_yaw from the camera, SetAcceleration latches through the dead band, then the physics steps) with
// the model's own Step as the physics and the engine-exact kick distance (no margin).
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "../StrafeModel.h"

using namespace strafe_model;

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

// kPi and kTwoPi come from the header (the latter is the same float as xrCore's PI_MUL_2).

// The reference peak printed by `python tools/strafe_sim.py --reference` (takeoff 9.282 m/s, heading 0,
// keys W, 6.0 s, N = 1): "reference sprint W N=1: peak=50.2393 kicks=600/600".
static const float kReferencePeak = 50.2393f;

static float AngleWrap(float a)
{
	while (a > kPi) a -= kTwoPi;
	while (a < -kPi) a += kTwoPi;
	return a;
}

static float DirAngle(const Vec3& v)
{
	return atan2f(v.x, v.z);
}

static float MaxDiff(const Vec3& a, const Vec3& b)
{
	float dx = fabsf(a.x - b.x), dy = fabsf(a.y - b.y), dz = fabsf(a.z - b.z);
	float m = dx > dy ? dx : dy;
	return m > dz ? m : dz;
}

static Vec3 V(float x, float y, float z)
{
	Vec3 v; v.x = x; v.y = y; v.z = z;
	return v;
}

// xrCore angle_normalize, replicated in float for the emulation of g_cl_Orientate.
static float angle_normalize_always(float a)
{
	float div = a / kTwoPi;
	int rnd = (div > 0) ? (int)floorf(div) : (int)ceilf(div);
	float frac = div - rnd;
	if (frac < 0) frac += 1.f;
	return frac * kTwoPi;
}

static float angle_normalize(float a)
{
	if (a >= 0 && a <= kTwoPi) return a;
	return angle_normalize_always(a);
}

// The emulated engine: one actor body, the latched vector, the model yaw and the camera yaw.
struct Engine
{
	State body;
	Vec3 latched;
	float model_yaw;
	float model_yaw_dest;   // r_model_yaw_dest of the turn without a movement bit
	float cam_yaw;
	unsigned mstate;        // movement bits of mstate_real, re-latched from the keys in the ground branch, and the turn bit
	int n;                  // physics steps per tick
	bool lockstep;          // what the snapshot reports as the lockstep state
	Params P;               // engine-exact parameters (kick margin 0)
	unsigned kicks, brakes, steps;
	float min_gain;         // smallest horizontal speed change over a step, to check "never decreases"
};

static const float kSprintGround = 92.82f;

// Sprinting on the ground at `takeoff` m/s with the camera at `heading`, keys held, latched ground vector.
static void EngineInit(Engine& e, float takeoff, float heading, unsigned keys, int n)
{
	memset(&e, 0, sizeof(e));
	e.n = n;
	e.lockstep = true;
	e.P = DefaultParams();
	e.P.kick_margin = 0.f;
	e.cam_yaw = heading;
	e.model_yaw = angle_normalize(-heading);
	e.mstate = keys & kMoveMask;
	Vec3 raw;
	KeyVector(keys, e.model_yaw, 0.f, raw);
	float m = sqrtf(raw.x * raw.x + raw.z * raw.z);
	e.latched = V(raw.x / m * kSprintGround, 0.f, raw.z / m * kSprintGround);
	e.body.v = V(raw.x / m * takeoff, 0.f, raw.z / m * takeoff);
	e.body.p = V(0.f, 0.f, 0.f);
	e.body.p0 = e.body.p;
	e.body.drag = V(0.f, 0.f, 0.f);
	e.min_gain = 1e9f;
}

static void FillSnapshot(const Engine& e, int t, unsigned keys, Snapshot& s)
{
	memset(&s, 0, sizeof(s));
	s.airborne = t >= 2;
	s.jumping = t >= 1;
	s.lockstep = e.lockstep;
	s.mstate = e.mstate;
	s.mstate_wishful = keys;
	s.hit_slowmo = 0.f;
	s.model_yaw = e.model_yaw;
	s.model_yaw_dest = e.model_yaw_dest;
	s.cam_yaw = e.cam_yaw;
	s.body_pos = e.body.p;
	s.vel = e.body.v;
	s.jump_depart = e.body.p0;
	s.latched = e.latched;
	s.n_steps = e.n;
	s.params = DefaultParams();
}

// One engine tick at tick index t (0 = the jump tick J, 1 = J+1 with the ground branch again, 2 = the first
// airborne tick the bot can act on). `keys` is mstate_wishful for this tick. Returns the controller output.
static Output EngineTick(Engine& e, Controller& c, const Settings& cfg, int t, unsigned keys)
{
	Snapshot s;
	FillSnapshot(e, t, keys, s);
	Output o = c.Tick(s, cfg);
	if (o.write_yaw) e.cam_yaw = o.yaw;

	// g_cl_CheckControls with the r_model_yaw of the previous tick.
	Vec3 cand;
	KeyVector(keys, e.model_yaw, 0.f, cand);
	if (t <= 1)
	{
		// Ground branch: the movement bits are re-latched from the keys and the vector is scaled.
		e.mstate = keys & kMoveMask;
		float m = sqrtf(cand.x * cand.x + cand.z * cand.z);
		if (m > 0.f) { cand.x *= kSprintGround / m; cand.z *= kSprintGround / m; }
	}

	// g_cl_Orientate: the model yaw follows the camera at once while a movement bit is latched; without one it
	// follows the 45 degree rule (the torso yaw is the negated camera yaw).
	if (e.mstate & kMoveMask)
	{
		e.model_yaw = angle_normalize(-e.cam_yaw);
		e.mstate &= ~kTurn;
	}
	else
	{
		bool turning = (e.mstate & kTurn) != 0;
		ModelYawStep(e.model_yaw, e.model_yaw_dest, turning, -e.cam_yaw, e.P.dt);
		if (turning) e.mstate |= kTurn;
		else e.mstate &= ~kTurn;
	}

	// g_Physics -> CPHMovementControl::Calculate -> SetAcceleration, then Jump on the jump tick.
	if (Accepts(e.latched, cand, 0.f)) e.latched = cand;
	if (t == 0)
	{
		float amag = sqrtf(e.latched.x * e.latched.x + e.latched.y * e.latched.y + e.latched.z * e.latched.z);
		if (amag < 1.f) amag = 1.f;
		e.body.v = V(e.body.v.x * 1.2f + e.latched.x / amag * 0.2f, 6.f, e.body.v.z * 1.2f + e.latched.z / amag * 0.2f);
		e.body.p0 = e.body.p;
	}

	for (int i = 0; i < e.n; ++i)
	{
		bool kicked = false, braked = false;
		float before = HSpeed(e.body.v);
		Step(e.body, e.latched, e.P, &kicked, &braked);
		float gain = HSpeed(e.body.v) - before;
		if (gain < e.min_gain) e.min_gain = gain;
		if (kicked) ++e.kicks;
		if (braked) ++e.brakes;
		++e.steps;
	}
	return o;
}

// The tick before the jump: on the ground, so the controller records the ground speed.
static Output PreJumpTick(Engine& e, Controller& c, const Settings& cfg, unsigned keys)
{
	Snapshot s;
	FillSnapshot(e, -1, keys, s);
	return c.Tick(s, cfg);
}

static Settings DefaultSettings()
{
	Settings cfg;
	cfg.side_override = 0;
	cfg.kick_margin = 0.003f;
	cfg.band_margin = 0.002f;
	cfg.debug = false;
	cfg.no_front_back = false;
	return cfg;
}

// Runs a whole sprint jump of `ticks` ticks at N = 1 and ends it with a landing tick.
// Returns the engine and the summary through the out parameters.
static void RunSprintJump(float heading, unsigned keys, int ticks, Engine& e, JumpStats& stats, int& summaries,
	int& yaw_writes, int& idle_lines, int& approx_lines)
{
	Controller c;
	Settings cfg = DefaultSettings();
	EngineInit(e, 9.282f, heading, keys, 1);
	summaries = 0; yaw_writes = 0; idle_lines = 0; approx_lines = 0;
	PreJumpTick(e, c, cfg, keys);
	for (int t = 0; t < ticks; ++t)
	{
		Output o = EngineTick(e, c, cfg, t, keys);
		if (o.write_yaw) ++yaw_writes;
		if (o.summary) { ++summaries; stats = o.stats; }
		if (o.idle_reason) ++idle_lines;
		if (o.approx_warning) ++approx_lines;
	}
	// The landing: the body stops jumping and the environment flips to ground.
	Snapshot s;
	FillSnapshot(e, ticks, keys, s);
	s.airborne = false;
	s.jumping = false;
	Output o = c.Tick(s, cfg);
	if (o.write_yaw) ++yaw_writes;
	if (o.summary) { ++summaries; stats = o.stats; }
	if (o.idle_reason) ++idle_lines;
	if (o.approx_warning) ++approx_lines;
}

static void test_keyvector_all_combinations()
{
	char buf[256];
	const float yaws[3] = { 0.f, 0.7f, -2.5f };
	for (int i = 0; i < 3; ++i)
	{
		// The test's yaw is the camera yaw; the engine rotates by rotateY(-r_model_yaw) with r_model_yaw = -camera yaw.
		const float yaw = yaws[i];
		const float model_yaw = -yaw;
		Vec3 v;
		bool ok = KeyVector(kFwd, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector W at yaw %.2f is (sin, 0, cos)", yaw);
		check(ok && fabsf(v.x - sinf(yaw)) < 1e-6f && fabsf(v.y) < 1e-6f && fabsf(v.z - cosf(yaw)) < 1e-6f, buf);

		ok = KeyVector(kLeft, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector A at yaw %.2f points at yaw - pi/2", yaw);
		check(ok && fabsf(AngleWrap(DirAngle(v) - (yaw - kPi / 2))) < 1e-5f && fabsf(HSpeed(v) - 1.f) < 1e-6f, buf);

		ok = KeyVector(kRight, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector D at yaw %.2f points at yaw + pi/2", yaw);
		check(ok && fabsf(AngleWrap(DirAngle(v) - (yaw + kPi / 2))) < 1e-5f && fabsf(HSpeed(v) - 1.f) < 1e-6f, buf);

		ok = KeyVector(kBack, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector S at yaw %.2f points at yaw + pi", yaw);
		check(ok && fabsf(AngleWrap(DirAngle(v) - (yaw + kPi))) < 1e-5f && fabsf(HSpeed(v) - 1.f) < 1e-6f, buf);

		ok = KeyVector(kFwd | kLeft, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector W+A at yaw %.2f has magnitude sqrt(2) at yaw - pi/4", yaw);
		check(ok && fabsf(HSpeed(v) - sqrtf(2.f)) < 1e-6f && fabsf(AngleWrap(DirAngle(v) - (yaw - kPi / 4))) < 1e-5f, buf);

		ok = KeyVector(kFwd | kRight, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector W+D at yaw %.2f has magnitude sqrt(2) at yaw + pi/4", yaw);
		check(ok && fabsf(HSpeed(v) - sqrtf(2.f)) < 1e-6f && fabsf(AngleWrap(DirAngle(v) - (yaw + kPi / 4))) < 1e-5f, buf);

		ok = KeyVector(kBack | kRight, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector S+D at yaw %.2f points at yaw + 3pi/4", yaw);
		check(ok && fabsf(AngleWrap(DirAngle(v) - (yaw + 3 * kPi / 4))) < 1e-5f, buf);

		ok = KeyVector(kBack | kLeft, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector S+A at yaw %.2f points at yaw - 3pi/4", yaw);
		check(ok && fabsf(AngleWrap(DirAngle(v) - (yaw - 3 * kPi / 4))) < 1e-5f, buf);

		ok = KeyVector(kFwd | kBack, model_yaw, 0.f, v);
		sprintf(buf, "KeyVector W+S at yaw %.2f cancels to zero and false", yaw);
		check(!ok && v.x == 0.f && v.y == 0.f && v.z == 0.f, buf);

		ok = KeyVector(kFwd, model_yaw, 0.25f, v);
		sprintf(buf, "KeyVector W at yaw %.2f with hit_slowmo 0.25 is scaled by 0.75", yaw);
		check(ok && fabsf(v.x - 0.75f * sinf(yaw)) < 1e-6f && fabsf(v.z - 0.75f * cosf(yaw)) < 1e-6f, buf);
	}
	Vec3 v;
	check(!KeyVector(0, 0.f, 0.f, v) && v.x == 0.f && v.z == 0.f, "KeyVector with no keys is zero and false");
	check(!KeyVector(kLeft | kRight, 1.f, 0.f, v), "KeyVector A+D cancels");

	check(KeyOffset(kFwd) == 0.f, "KeyOffset W is 0");
	check(fabsf(KeyOffset(kRight) - kPi / 2) < 1e-6f, "KeyOffset D is +pi/2");
	check(fabsf(KeyOffset(kLeft) + kPi / 2) < 1e-6f, "KeyOffset A is -pi/2");
	check(fabsf(KeyOffset(kBack) - kPi) < 1e-6f, "KeyOffset S is pi");
	check(fabsf(KeyOffset(kFwd | kRight) - kPi / 4) < 1e-6f, "KeyOffset W+D is +pi/4");
	check(fabsf(KeyOffset(kFwd | kLeft) + kPi / 4) < 1e-6f, "KeyOffset W+A is -pi/4");
	check(fabsf(KeyOffset(kBack | kRight) - 3 * kPi / 4) < 1e-6f, "KeyOffset S+D is +3pi/4");
	check(fabsf(KeyOffset(kBack | kLeft) + 3 * kPi / 4) < 1e-6f, "KeyOffset S+A is -3pi/4");
	check(KeyOffset(0) == 0.f && KeyOffset(kFwd | kBack) == 0.f, "KeyOffset of no keys and of cancelling keys is 0");
}

static Vec3 DirAt(float deg)
{
	float a = deg * kPi / 180.f;
	return V(sinf(a), 0.f, cosf(a));
}

static void test_accepts_predicate()
{
	const Vec3 latched = V(0.f, 0.f, 1.f);
	check(!Accepts(latched, DirAt(2.80f), 0.f), "Accepts: 2.80 degrees from the latched direction stays in the band");
	check(Accepts(latched, DirAt(2.95f), 0.f), "Accepts: 2.95 degrees leaves the band");
	check(Accepts(V(0.f, 0.f, 92.82f), latched, 0.f), "Accepts: magnitude 92.82 versus 1 relatches by the magnitude rule");
	check(Accepts(V(0.f, 0.f, 0.f), latched, 0.f), "Accepts: a zero latched vector accepts any input");
	check(Accepts(latched, V(0.f, 0.f, 0.f), 0.f), "Accepts: a zero input is always latched");
	check(!Accepts(latched, V(0.f, 0.f, 1.4f), 0.f), "Accepts: magnitude 1 versus 1.4 in the same direction keeps");
	check(!Accepts(latched, DirAt(2.95f), 0.002f), "Accepts: band_margin 0.002 turns the 2.95 degree case into a keep");
	check(Accepts(latched, DirAt(3.1f), 0.002f), "Accepts: 3.1 degrees leaves the band widened by 0.002");
	Vec3 diag = DirAt(45.f);
	check(!Accepts(diag, DirAt(45.f + 3.5f), 0.f), "Accepts: 3.5 degrees from a diagonal stays in the band");
	check(Accepts(diag, DirAt(45.f + 4.1f), 0.f), "Accepts: 4.1 degrees from a diagonal leaves the band");
}

static void test_band_edge()
{
	char buf[256];
	const Vec3 dirs[2] = { V(0.f, 0.f, 1.f), DirAt(45.f) };
	for (int i = 0; i < 2; ++i)
		for (int sign = -1; sign <= 1; sign += 2)
		{
			float off = 0.f;
			bool ok = BandEdge(dirs[i], sign, 0.002f, off);
			float base = DirAngle(dirs[i]);
			Vec3 at = V(sinf(base + sign * off), 0.f, cosf(base + sign * off));
			Vec3 before = V(sinf(base + sign * (off - 1e-5f)), 0.f, cosf(base + sign * (off - 1e-5f)));
			sprintf(buf, "BandEdge dir %d sign %+d: offset %.5f leaves the band and %.5f does not", i, sign, off, off - 1e-5f);
			check(ok && off > 0.f && off < 0.1f && MaxDiff(at, dirs[i]) >= 0.052f && MaxDiff(before, dirs[i]) < 0.052f, buf);
			sprintf(buf, "BandEdge dir %d sign %+d: Accepts agrees", i, sign);
			check(Accepts(dirs[i], at, 0.002f) && !Accepts(dirs[i], before, 0.002f), buf);
		}
	float off = 0.f;
	bool ok = BandEdge(V(0.f, 0.f, 1.f), 1, 0.002f, off);
	check(ok && fabsf(off - asinf(0.052f)) < 1e-5f, "BandEdge along z is asin(0.052)");
	check(!BandEdge(V(0.f, 0.f, 0.f), 1, 0.002f, off), "BandEdge of a zero vector is false");
}

static void test_wrap_to_negative()
{
	char buf[256];
	const float yaws[7] = { 0.f, 1.f, -1.f, 7.f, -7.f, kTwoPi, -kTwoPi };
	for (int i = 0; i < 7; ++i)
	{
		float w = WrapToNegative(yaws[i]);
		sprintf(buf, "WrapToNegative(%.3f) = %.6f lies in (-2pi, 0] and keeps the direction", yaws[i], w);
		check(w > -kTwoPi && w <= 0.f && fabsf(sinf(w) - sinf(yaws[i])) < 1e-5f && fabsf(cosf(w) - cosf(yaws[i])) < 1e-5f, buf);
		sprintf(buf, "angle_normalize(-WrapToNegative(%.3f)) is the identity", yaws[i]);
		check(angle_normalize(-w) == -w, buf);
	}
}

static void test_optimum_cases()
{
	char buf[256];
	Params P = DefaultParams();
	const float lim = P.kick_dist - P.kick_margin - 1e-4f;
	State s;
	memset(&s, 0, sizeof(s));
	Vec3 out;

	s.p = V(0.f, 0.f, 0.1f);
	s.v = V(0.f, 0.f, 11.f);
	check(Optimum(s, -1, P, out) && MaxDiff(out, V(0.f, 0.f, 1.f)) < 1e-6f, "Optimum at |d| 0.1 is the velocity direction");
	check(StepKicks(s, out, P), "Optimum at |d| 0.1 kicks");

	s.p = V(0.f, 0.f, 1.f);
	float phi = acosf(lim / 1.f);
	check(Optimum(s, -1, P, out) && fabsf(AngleWrap(DirAngle(out) - 0.f) + phi) < 1e-4f && fabsf(HSpeed(out) - 1.f) < 1e-6f,
		"Optimum at |d| 1 side -1 sits acos(lim) on the yaw-decreasing side");
	sprintf(buf, "Optimum at |d| 1 side -1 kicks (d.a = %.5f)", out.z);
	check(StepKicks(s, out, P), buf);
	check(Optimum(s, 1, P, out) && fabsf(AngleWrap(DirAngle(out) - 0.f) - phi) < 1e-4f, "Optimum at |d| 1 side +1 mirrors");
	check(StepKicks(s, out, P), "Optimum at |d| 1 side +1 kicks");

	s.p = V(0.f, 0.f, 5.f);
	s.v = V(20.f, 0.f, 0.f);
	check(Optimum(s, -1, P, out) && MaxDiff(out, V(1.f, 0.f, 0.f)) < 1e-6f, "Optimum with v perpendicular to d at |d| 5 is the velocity direction");
	check(StepKicks(s, out, P), "Optimum with v perpendicular to d kicks");

	s.p = V(3.f, 0.f, 4.f);
	s.v = V(6.f, 0.f, 8.f);
	check(Optimum(s, 1, P, out) && StepKicks(s, out, P), "Optimum at |d| 5 along v, side +1, kicks");
	check(fabsf(AngleWrap(DirAngle(out) - DirAngle(s.p)) - acosf(lim / 5.f)) < 1e-4f, "Optimum at |d| 5 along v sits acos(lim/5) from d");

	s.v = V(0.f, 0.f, 0.f);
	check(!Optimum(s, 1, P, out), "Optimum with zero horizontal velocity is false");
}

static void test_step_hand_computed()
{
	Params P = DefaultParams();
	State s;
	memset(&s, 0, sizeof(s));
	s.v = V(0.f, 6.f, 11.338f);
	Vec3 latched = V(0.f, 0.f, 92.82f);
	bool kicked = false, braked = false;
	Step(s, latched, P, &kicked, &braked);
	const float vz = 11.338f + 0.01f * (1000.f + 742.56f) / 80.f;
	check(fabsf(s.v.z - vz) < 1e-4f, "Step: v.z = 11.338 + 0.01 * (1000 + 742.56) / 80");
	check(fabsf(s.v.y - (6.f - 0.1962f)) < 1e-5f, "Step: v.y = 6 - 0.1962");
	check(fabsf(s.v.x) < 1e-6f, "Step: v.x stays 0");
	check(fabsf(s.p.z - 0.01f * s.v.z) < 1e-6f, "Step: p.z = 0.01 * v.z (semi-implicit Euler)");
	check(fabsf(s.p.y - 0.01f * s.v.y) < 1e-6f, "Step: p.y = 0.01 * v.y");
	check(kicked && !braked, "Step: the first step kicks and does not brake");
	const float speed = sqrtf(s.v.x * s.v.x + s.v.y * s.v.y + s.v.z * s.v.z);
	check(fabsf(s.drag.z + s.v.z * speed * P.k_l) < 1e-6f, "Step: the drag for the next step is -v * |v| * k_l");

	Step(s, V(0.f, 0.f, -92.82f), P, &kicked, &braked);
	check(braked, "Step: a latched vector pointing backwards brakes");
	check(kicked, "Step: the backwards vector still kicks (d.a is negative)");

	// No control force below control_min (the kick still fires along any non-zero latched direction), and
	// neither a kick nor a brake without a latched direction.
	State z;
	memset(&z, 0, sizeof(z));
	z.v = V(0.f, 0.f, 10.f);
	Step(z, V(0.f, 0.f, 0.05f), P, &kicked, &braked);
	check(kicked && !braked && fabsf(z.v.z - (10.f + 0.01f * 1000.f / 80.f)) < 1e-5f, "Step: a latched vector under control_min kicks without a control force");
	Step(z, V(0.f, 0.f, 0.f), P, &kicked, &braked);
	check(!kicked && !braked, "Step: a zero latched vector neither kicks nor brakes");
}

static void test_step_speed_cap()
{
	Params P = DefaultParams();
	// Falling faster than the cap allows: only the horizontal components are divided by |v| / 150.
	State s;
	memset(&s, 0, sizeof(s));
	s.v = V(100.f, -120.f, 0.f);
	Step(s, V(0.f, 0.f, 0.f), P, 0, 0);
	const float vy = -120.f - 0.01f * 19.62f;
	const float mag = sqrtf(100.f * 100.f + vy * vy);
	check(fabsf(s.v.x - 100.f / (mag / 150.f)) < 1e-3f, "Step: the falling cap divides v.x by |v| / 150");
	check(fabsf(s.v.y - vy) < 1e-4f, "Step: the falling cap leaves v.y alone");
	check(fabsf(s.p.x - 1.f) < 1e-5f, "Step: the falling cap does not move the body (p.x = 0.01 * 100)");
	// Below the cap nothing happens.
	State t;
	memset(&t, 0, sizeof(t));
	t.v = V(40.f, -100.f, 0.f);
	Step(t, V(0.f, 0.f, 0.f), P, 0, 0);
	check(fabsf(t.v.x - 40.f) < 1e-6f, "Step: no cap below 150 m/s");
	// Faster than the cap downward: CutVelocity scales the whole vector and moves the body by the removed
	// velocity over one step.
	State u;
	memset(&u, 0, sizeof(u));
	u.v = V(30.f, -160.f, 0.f);
	Step(u, V(0.f, 0.f, 0.f), P, 0, 0);
	const float uy = -160.f - 0.01f * 19.62f;
	const float umag = sqrtf(30.f * 30.f + uy * uy);
	const float uf = umag / 150.f;
	check(fabsf(u.v.x - 30.f / uf) < 1e-3f && fabsf(u.v.y - uy / uf) < 1e-3f, "Step: CutVelocity scales the whole vector to 150 m/s");
	check(fabsf(u.p.x - (0.3f + 0.01f * (30.f / uf - 30.f))) < 1e-4f, "Step: CutVelocity moves the body by the removed velocity over one step");
}

static void test_long_fall_cap_ends_the_gain()
{
	// A 12 s fall (the cnpptower void takes about 16 s): the cap engages about 7.5 s after the jump and the
	// horizontal speed then decreases; the peak lies before that and the self-check stays clean.
	Engine e;
	JumpStats stats;
	memset(&stats, 0, sizeof(stats));
	int summaries, yaw_writes, idle_lines, approx_lines;
	RunSprintJump(0.f, kFwd, 1200, e, stats, summaries, yaw_writes, idle_lines, approx_lines);
	check(summaries == 1, "long fall: one summary");
	check(stats.mismatch_a == 0 && stats.mismatch_b == 0, "long fall: no self-check mismatch through the cap");
	check(stats.peak > 55.f && stats.peak < 70.f, "long fall: the peak lies between 55 and 70 ups");
	check(stats.end < stats.peak - 10.f, "long fall: the cap has cut the horizontal speed well below the peak by 12 s");
	char buf[128];
	sprintf(buf, "long fall: peak %.3f end %.3f kicks %u ticks %u", stats.peak, stats.end, stats.kicks, stats.ticks);
	check(true, buf);
}

static void test_synthetic_sprint_jump()
{
	char buf[256];
	Engine e;
	JumpStats stats;
	memset(&stats, 0, sizeof(stats));
	int summaries, yaw_writes, idle_lines, approx_lines;
	RunSprintJump(0.f, kFwd, 600, e, stats, summaries, yaw_writes, idle_lines, approx_lines);
	sprintf(buf, "synthetic sprint jump: the engine kicks on all 600 steps (%u)", e.kicks);
	check(e.kicks == 600, buf);
	check(e.brakes == 0, "synthetic sprint jump: no brake");
	sprintf(buf, "synthetic sprint jump: the horizontal speed never decreases (min gain %.3e)", e.min_gain);
	check(e.min_gain >= 0.f, buf);
	const float final_speed = HSpeed(e.body.v);
	sprintf(buf, "synthetic sprint jump: final speed %.4f within 0.5%% of the reference %.4f", final_speed, kReferencePeak);
	check(fabsf(final_speed - kReferencePeak) <= 0.005f * kReferencePeak, buf);
	check(summaries == 1, "synthetic sprint jump: one summary on landing");
	check(yaw_writes == 598, "synthetic sprint jump: the yaw is written on every active tick (598)");
	check(idle_lines == 0 && approx_lines == 0, "synthetic sprint jump: no idle line and no approximation warning");
	sprintf(buf, "summary: ticks %u kicks %u relatch %u mismatch %u/%u verr %.2e brake %u side %d",
		stats.ticks, stats.kicks, stats.relatch, stats.mismatch_a, stats.mismatch_b, stats.verr, stats.brake, stats.side);
	printf("%s\n", buf);
	check(stats.ticks == 598 && stats.kicks == 598, "summary: 598 active ticks, 598 predicted kicks");
	check(stats.mismatch_a == 0 && stats.mismatch_b == 0, "summary: no self-check mismatch");
	check(stats.verr <= 1e-4f, "summary: verr at most 1e-4");
	check(stats.brake == 0, "summary: no brake");
	check(stats.side == -1, "summary: side left by default (no lean)");
	check(fabsf(stats.ground - 9.282f) < 1e-6f, "summary: ground speed 9.282 from the one-tick history");
	sprintf(buf, "summary: takeoff %.4f is the speed read on the first active tick", stats.takeoff);
	check(stats.takeoff > 11.3f && stats.takeoff < 11.9f, buf);
	sprintf(buf, "summary: peak %.4f and end %.4f equal the final speed", stats.peak, stats.end);
	check(fabsf(stats.peak - final_speed) < 1e-6f && fabsf(stats.end - final_speed) < 1e-6f, buf);
	check(stats.relatch > 0 && stats.relatch < 598, "summary: some relatches, not one per tick");
}

static void test_heading_invariance()
{
	char buf[256];
	float lo = 1e9f, hi = -1e9f;
	bool all_kicked = true, all_clean = true;
	for (int h = 0; h < 36; ++h)
	{
		Engine e;
		JumpStats stats;
		memset(&stats, 0, sizeof(stats));
		int summaries, yaw_writes, idle_lines, approx_lines;
		RunSprintJump(h * 10.f * kPi / 180.f, kFwd, 600, e, stats, summaries, yaw_writes, idle_lines, approx_lines);
		if (e.kicks != 600 || e.brakes != 0) all_kicked = false;
		if (summaries != 1 || stats.mismatch_a != 0 || stats.mismatch_b != 0 || stats.verr > 1e-4f) all_clean = false;
		float peak = HSpeed(e.body.v);
		if (peak < lo) lo = peak;
		if (peak > hi) hi = peak;
		if (e.kicks != 600)
		{
			sprintf(buf, "heading %d: kicks %u/600", h * 10, e.kicks);
			printf("%s\n", buf);
		}
	}
	check(all_kicked, "heading invariance: zero lost kicks and no brake at 36 headings");
	check(all_clean, "heading invariance: one clean summary at every heading");
	sprintf(buf, "heading invariance: peak spread %.4f (%.4f .. %.4f) at most 0.15", hi - lo, lo, hi);
	check(hi - lo <= 0.15f, buf);
}

static void test_controller_idle_without_move_bits()
{
	Controller c;
	Settings cfg = DefaultSettings();
	Engine e;
	EngineInit(e, 9.282f, 0.f, kFwd, 1);
	PreJumpTick(e, c, cfg, kFwd);
	int idle = 0, writes = 0, summaries = 0;
	const char* reason = 0;
	for (int t = 0; t < 200; ++t)
	{
		// The movement key is held on the jump tick and released on the tick after it, so the ground branch of
		// J+1 clears the movement bits of mstate_real; pressing W again in the air does not bring them back.
		unsigned keys = (t == 1) ? 0u : kFwd;
		Output o = EngineTick(e, c, cfg, t, keys);
		if (o.idle_reason) { ++idle; reason = o.idle_reason; }
		if (o.write_yaw) ++writes;
		if (o.summary) ++summaries;
	}
	check(e.mstate == 0, "idle: the emulation cleared the movement bits at J+1");
	check(idle == 1 && reason && strcmp(reason, "movement bits not latched") == 0, "idle: exactly one 'movement bits not latched' line");
	check(writes == 0, "idle: the yaw is never written");
	check(summaries == 0, "idle: no summary");
	check(c.CurrentSide() == 0, "idle: no side while idle");
	// The jump ends; nothing is printed, and the next jump with the bits latched is steered again.
	Snapshot s;
	FillSnapshot(e, 200, kFwd, s);
	s.airborne = false; s.jumping = false;
	Output o = c.Tick(s, cfg);
	check(!o.summary && !o.idle_reason && !o.write_yaw, "idle: the end of the skipped jump prints nothing");
	Engine e2;
	EngineInit(e2, 9.282f, 0.f, kFwd, 1);
	PreJumpTick(e2, c, cfg, kFwd);
	writes = 0; idle = 0;
	for (int t = 0; t < 50; ++t)
	{
		Output o2 = EngineTick(e2, c, cfg, t, kFwd);
		if (o2.write_yaw) ++writes;
		if (o2.idle_reason) ++idle;
	}
	FillSnapshot(e2, 50, kFwd, s);
	s.airborne = false; s.jumping = false;
	o = c.Tick(s, cfg);
	check(writes == 48 && idle == 0 && o.summary && o.stats.ticks == 48, "idle: the next jump is steered and summarised");
}

static void test_controller_key_change_mid_jump()
{
	char buf[256];
	Controller c;
	Settings cfg = DefaultSettings();
	Engine e;
	EngineInit(e, 9.282f, 0.f, kFwd, 1);
	PreJumpTick(e, c, cfg, kFwd);
	const int change_tick = 30;
	unsigned kicks_before = 0;
	int writes = 0;
	int summaries = 0;
	JumpStats stats;
	memset(&stats, 0, sizeof(stats));
	for (int t = 0; t < 600; ++t)
	{
		// W then W+D from tick 30: the D offset rotates the accelerating direction toward the displacement, so
		// the tick of the change (old yaw, new offset) lands inside the forbidden cone and loses its kick.
		unsigned keys = (t < change_tick) ? kFwd : (kFwd | kRight);
		if (t == 2) kicks_before = e.kicks;
		Output o = EngineTick(e, c, cfg, t, keys);
		if (o.write_yaw) ++writes;
		if (o.summary) { ++summaries; stats = o.stats; }
	}
	Snapshot s;
	FillSnapshot(e, 600, kFwd | kRight, s);
	s.airborne = false; s.jumping = false;
	Output o = c.Tick(s, cfg);
	if (o.summary) { ++summaries; stats = o.stats; }
	const unsigned engine_kicks_active = e.kicks - kicks_before;
	sprintf(buf, "key change: the engine lost exactly one kick during the active ticks (%u of 598)", engine_kicks_active);
	check(engine_kicks_active == 597, buf);
	check(summaries == 1, "key change: one summary");
	sprintf(buf, "key change: the summary counts the lost kick (kicks %u ticks %u)", stats.kicks, stats.ticks);
	check(stats.ticks == 598 && stats.kicks == engine_kicks_active, buf);
	sprintf(buf, "key change: no self-check mismatch (%u/%u verr %.2e)", stats.mismatch_a, stats.mismatch_b, stats.verr);
	check(stats.mismatch_a == 0 && stats.mismatch_b == 0 && stats.verr <= 1e-4f, buf);
	check(writes == 598, "key change: the yaw is written on every active tick");
	check(e.brakes == 0 && stats.brake == 0, "key change: no brake");
	sprintf(buf, "key change: final speed %.4f stays within 1%% of the reference", HSpeed(e.body.v));
	check(fabsf(HSpeed(e.body.v) - kReferencePeak) <= 0.01f * kReferencePeak, buf);
}

static void test_controller_summary_once_on_disable()
{
	Controller c;
	Settings cfg = DefaultSettings();
	Engine e;
	EngineInit(e, 9.282f, 0.f, kFwd, 1);
	check(!c.Finish().summary, "disable: Finish on an idle controller prints nothing");
	PreJumpTick(e, c, cfg, kFwd);
	float last = 0.f;
	for (int t = 0; t < 50; ++t)
	{
		// The controller reads the velocity at the start of the tick, before the tick's physics.
		if (t == 49) last = HSpeed(e.body.v);
		EngineTick(e, c, cfg, t, kFwd);
	}
	check(c.CurrentSide() == -1, "disable: the side is left while active");
	Output f = c.Finish();
	check(f.summary && f.stats.ticks == 48 && f.stats.kicks == 48, "disable: Finish mid-jump prints one summary with the stats so far");
	check(fabsf(f.stats.end - last) < 1e-6f && fabsf(f.stats.peak - last) < 1e-6f, "disable: end and peak are the last speed read");
	check(!f.write_yaw, "disable: Finish does not write the yaw");
	check(!c.Finish().summary, "disable: a second Finish prints nothing");
	check(c.CurrentSide() == 0, "disable: no side after Finish");
}

static void test_controller_summary_on_landing()
{
	Controller c;
	Settings cfg = DefaultSettings();
	Engine e;
	EngineInit(e, 9.282f, 0.f, kFwd, 1);
	PreJumpTick(e, c, cfg, kFwd);
	for (int t = 0; t < 100; ++t) EngineTick(e, c, cfg, t, kFwd);
	// The void end: the body is disabled, so JumpState() turns false one update before Environment() flips.
	Snapshot s;
	FillSnapshot(e, 100, kFwd, s);
	s.jumping = false;
	Output o = c.Tick(s, cfg);
	check(o.summary && o.stats.ticks == 98, "landing: the summary prints on the first tick the gate fails");
	check(fabsf(o.stats.end - HSpeed(e.body.v)) < 1e-6f, "landing: end is the speed read on the leaving tick");
	check(!o.write_yaw, "landing: the camera is released");
	check(c.CurrentSide() == 0, "landing: no side after the summary");
	s.airborne = false;
	int summaries = 0, writes = 0, idle = 0;
	for (int i = 0; i < 10; ++i)
	{
		Output p = c.Tick(s, cfg);
		if (p.summary) ++summaries;
		if (p.write_yaw) ++writes;
		if (p.idle_reason) ++idle;
	}
	check(summaries == 0 && writes == 0 && idle == 0, "landing: nothing more after the summary");
	// The same with airborne and jumping clearing on the same tick.
	Controller c2;
	Engine e2;
	EngineInit(e2, 9.282f, 0.f, kFwd, 1);
	PreJumpTick(e2, c2, cfg, kFwd);
	for (int t = 0; t < 100; ++t) EngineTick(e2, c2, cfg, t, kFwd);
	FillSnapshot(e2, 100, kFwd, s);
	s.jumping = false; s.airborne = false;
	o = c2.Tick(s, cfg);
	check(o.summary && o.stats.ticks == 98, "landing: summary when airborne and jumping clear together");
	check(!c2.Tick(s, cfg).summary, "landing: only once");
}

static void test_controller_n2_lost_kicks_logged()
{
	char buf[256];
	Controller c;
	Settings cfg = DefaultSettings();
	Engine e;
	EngineInit(e, 9.282f, 0.f, kFwd, 2);
	PreJumpTick(e, c, cfg, kFwd);
	int approx = 0;
	unsigned kicks_before = 0;
	for (int t = 0; t < 300; ++t)
	{
		if (t == 2) kicks_before = e.kicks;
		Output o = EngineTick(e, c, cfg, t, kFwd);
		if (o.approx_warning) ++approx;
	}
	Output f = c.Finish();
	check(approx == 1, "N=2: the approximation warning is raised exactly once");
	sprintf(buf, "N=2: kicks %u < ticks %u * 2 (engine %u/600)", f.stats.kicks, f.stats.ticks, e.kicks);
	check(f.summary && f.stats.ticks == 298 && f.stats.kicks < f.stats.ticks * 2, buf);
	check(e.steps == 600 && kicks_before == 3, "N=2: 600 steps, three kicks on the four uncontrolled steps");
	sprintf(buf, "N=2: the predicted kicks (%u) equal the engine's kicks on the active ticks (%u)", f.stats.kicks, e.kicks - kicks_before);
	check(f.stats.kicks == e.kicks - kicks_before, buf);
	sprintf(buf, "N=2: no self-check mismatch (%u/%u verr %.2e)", f.stats.mismatch_a, f.stats.mismatch_b, f.stats.verr);
	check(f.stats.mismatch_a == 0 && f.stats.mismatch_b == 0 && f.stats.verr <= 1e-4f, buf);
	// Lockstep off raises the warning too, even at one step per update.
	Controller c3;
	Engine e3;
	EngineInit(e3, 9.282f, 0.f, kFwd, 1);
	e3.lockstep = false;
	PreJumpTick(e3, c3, cfg, kFwd);
	approx = 0;
	for (int t = 0; t < 20; ++t)
	{
		Output o = EngineTick(e3, c3, cfg, t, kFwd);
		if (o.approx_warning) ++approx;
	}
	check(approx == 1, "lockstep off: the approximation warning is raised exactly once");
}

// tas_strafebot_nofrontback: a whole jump with constant `keys`; counts yaw writes, summaries and idle lines.
static void NoFrontBackJump(bool on, unsigned keys, int& writes, int& summaries, int& idle_lines)
{
	Controller c;
	Settings cfg = DefaultSettings();
	cfg.no_front_back = on;
	Engine e;
	EngineInit(e, 9.282f, 0.f, kFwd, 1);
	PreJumpTick(e, c, cfg, keys);
	writes = summaries = idle_lines = 0;
	for (int t = 0; t < 100; ++t)
	{
		Output o = EngineTick(e, c, cfg, t, keys);
		if (o.write_yaw) ++writes;
		if (o.summary) ++summaries;
		if (o.idle_reason) ++idle_lines;
	}
}

static void test_no_front_back()
{
	char buf[256];
	int w, s, i;
	NoFrontBackJump(false, kFwd, w, s, i);
	check(w > 0, "nofrontback off: a W jump is steered");
	const unsigned silent[] = { kFwd, kBack, kFwd | kBack, kFwd | kLeft | kRight };
	for (unsigned k = 0; k < sizeof(silent) / sizeof(silent[0]); ++k)
	{
		NoFrontBackJump(true, silent[k], w, s, i);
		sprintf(buf, "nofrontback on: keys 0x%x write nothing (writes %d)", silent[k], w);
		check(w == 0, buf);
		if (silent[k] != (kFwd | kBack))
		{
			sprintf(buf, "nofrontback on: keys 0x%x give no summary and no idle line (%d, %d)", silent[k], s, i);
			check(s == 0 && i == 0, buf);
		}
	}
	const unsigned steered[] = { kLeft, kRight, kFwd | kLeft, kFwd | kRight, kBack | kRight };
	for (unsigned k = 0; k < sizeof(steered) / sizeof(steered[0]); ++k)
	{
		NoFrontBackJump(true, steered[k], w, s, i);
		sprintf(buf, "nofrontback on: keys 0x%x steer (writes %d)", steered[k], w);
		check(w > 0, buf);
	}

	// Mid-jump: W (no steering), W+D (begins), W (summary, no writes), W+D (resumes).
	Controller c;
	Settings cfg = DefaultSettings();
	cfg.no_front_back = true;
	Engine e;
	EngineInit(e, 9.282f, 0.f, kFwd, 1);
	PreJumpTick(e, c, cfg, kFwd);
	int wa = 0, wb = 0, wc = 0, wd = 0, sum_b = 0, sum_c = 0, sum_c_first = 0, sum_d = 0, idle = 0;
	for (int t = 0; t < 200; ++t)
	{
		const bool strafe = (t >= 30 && t < 80) || t >= 120;
		const unsigned keys = strafe ? (kFwd | kRight) : kFwd;
		Output o = EngineTick(e, c, cfg, t, keys);
		if (o.idle_reason) ++idle;
		if (t < 30) { if (o.write_yaw) ++wa; }
		else if (t < 80) { if (o.write_yaw) ++wb; if (o.summary) ++sum_b; }
		else if (t < 120) { if (o.write_yaw) ++wc; if (o.summary) { ++sum_c; if (t == 80) sum_c_first = 1; } }
		else { if (o.write_yaw) ++wd; if (o.summary) ++sum_d; }
	}
	sprintf(buf, "nofrontback mid-jump: W writes nothing (%d)", wa);
	check(wa == 0 && idle == 0, buf);
	sprintf(buf, "nofrontback mid-jump: adding D starts steering (%d writes)", wb);
	check(wb > 0 && sum_b == 0, buf);
	sprintf(buf, "nofrontback mid-jump: releasing D ends the summary on the first tick (%d summaries, first %d) and stops writes (%d)", sum_c, sum_c_first, wc);
	check(sum_c == 1 && sum_c_first == 1 && wc == 0, buf);
	sprintf(buf, "nofrontback mid-jump: re-adding D resumes steering (%d writes)", wd);
	check(wd > 0, buf);
}

// An actor standing in the air after a lift exit: at rest, the camera and the model at 0, `bits` as the latched
// movement bits of mstate_real, no latched vector, depart position at the body. EngineTick with t >= 2 then runs
// airborne ticks (jumping, no ground branch, no jump).
static void EngineInitAir(Engine& e, unsigned bits)
{
	memset(&e, 0, sizeof(e));
	e.n = 1;
	e.lockstep = true;
	e.P = DefaultParams();
	e.P.kick_margin = 0.f;
	e.mstate = bits;
	e.min_gain = 1e9f;
}

static void test_model_yaw_step()
{
	char buf[256];
	const float dt = 0.01f;
	const float mot = kTwoPi * dt;
	float m = 1.f, d = 1.f;
	bool turning = false;
	ModelYawStep(m, d, turning, 1.5f, dt);
	check(m == 1.f && d == 1.f && !turning, "ModelYawStep: no trigger inside 45 degrees, nothing changes");
	ModelYawStep(m, d, turning, 2.f, dt);
	check(m == 1.f && d == 2.f && turning, "ModelYawStep: a trigger sets dest and the turn bit and does not move the model");
	ModelYawStep(m, d, turning, 2.f, dt);
	sprintf(buf, "ModelYawStep: the next update moves by 2 pi * dt (model %.6f)", m);
	check(fabsf(m - (1.f + mot)) < 1e-6f && d == 2.f && turning, buf);
	ModelYawStep(m, d, turning, 2.f, dt);
	check(fabsf(m - (1.f + 2.f * mot)) < 1e-6f && turning, "ModelYawStep: 3.6 degrees per update");

	m = 1.99f; d = 2.f; turning = true;
	ModelYawStep(m, d, turning, 2.f, dt);
	check(fabsf(m - 2.f) < 1e-6f && turning, "ModelYawStep: the last step reaches dest, the bit stays for one update");
	ModelYawStep(m, d, turning, 2.f, dt);
	check(fabsf(m - 2.f) < 1e-6f && !turning, "ModelYawStep: arrival clears the bit");
	m = 1.9995f; d = 2.f; turning = true;
	ModelYawStep(m, d, turning, 2.f, dt);
	check(!turning && fabsf(m - 2.f) < 1e-6f, "ModelYawStep: the update that clears the bit still moves");

	m = 1.f; d = 2.f; turning = true;
	ModelYawStep(m, d, turning, 0.f, dt);
	sprintf(buf, "ModelYawStep: a reversal of the camera turns back at once (model %.6f dest %.3f)", m, d);
	check(d == 0.f && turning && fabsf(m - (1.f - mot)) < 1e-6f, buf);

	m = 0.05f; d = 0.05f; turning = false;
	ModelYawStep(m, d, turning, 6.25f, dt);
	check(m == 0.05f && d == 6.25f && turning, "ModelYawStep: wrap at 0, the plain difference triggers");
	ModelYawStep(m, d, turning, 6.25f, dt);
	sprintf(buf, "ModelYawStep: wrap at 0, the turn goes the short way through 0 (model %.6f)", m);
	check(fabsf(m - (0.05f - mot + kTwoPi)) < 1e-5f && turning, buf);

	m = 3.f; d = 3.f; turning = false;
	ModelYawStep(m, d, turning, -0.5f, dt);
	check(fabsf(d - (kTwoPi - 0.5f)) < 1e-5f && turning, "ModelYawStep: the torso yaw is normalised to 0..2 pi");

	check(kFreeHorizon == 15, "kFreeHorizon is 15");
}

static void test_rearm()
{
	Settings cfg = DefaultSettings();
	cfg.side_override = 2;
	const unsigned keys = kFwd | kRight;
	for (int variant = 0; variant < 2; ++variant)
	{
		const char* name = variant == 0 ? "bits 0" : "mstate 2";
		char buf[256];
		Controller c;
		Engine e;
		EngineInitAir(e, 0);
		Output o = EngineTick(e, c, cfg, 2, 0);
		sprintf(buf, "rearm %s: a jump without keys and bits is idle once", name);
		check(o.idle_reason && strcmp(o.idle_reason, "movement bits not latched") == 0 && !o.write_yaw, buf);
		if (variant == 1) e.mstate = kBack;
		int writes = 0, idle = 0;
		for (int t = 0; t < 5; ++t)
		{
			o = EngineTick(e, c, cfg, 3 + t, keys);
			if (o.write_yaw) ++writes;
			if (o.idle_reason) ++idle;
		}
		sprintf(buf, "rearm %s: no yaw write before the re-arm (%d writes, %d idle lines)", name, writes, idle);
		check(writes == 0 && idle == 0, buf);
		c.Rearm();
		o = EngineTick(e, c, cfg, 8, keys);
		sprintf(buf, "rearm %s: the tick after Rearm() writes the yaw", name);
		check(o.write_yaw && !o.idle_reason, buf);

		// Without Rearm() nothing writes.
		Controller c2;
		Engine e2;
		EngineInitAir(e2, 0);
		EngineTick(e2, c2, cfg, 2, 0);
		if (variant == 1) e2.mstate = kBack;
		writes = 0;
		for (int t = 0; t < 10; ++t)
			if (EngineTick(e2, c2, cfg, 3 + t, keys).write_yaw) ++writes;
		sprintf(buf, "rearm %s: without Rearm() the yaw is never written (%d)", name, writes);
		check(writes == 0, buf);
	}

	// A tick with jumping false clears the free state: a later airborne tick without bits is idle again.
	Controller c;
	Engine e;
	EngineInitAir(e, 0);
	EngineTick(e, c, cfg, 2, 0);
	c.Rearm();
	Snapshot s;
	FillSnapshot(e, 2, keys, s);
	s.jumping = false;
	Output o = c.Tick(s, cfg);
	check(!o.write_yaw && !o.summary, "rearm: a tick with jumping false writes nothing");
	o = EngineTick(e, c, cfg, 3, keys);
	check(!o.write_yaw && o.idle_reason && strcmp(o.idle_reason, "movement bits not latched") == 0,
		"rearm: after jumping cleared, an airborne tick without bits is idle again");
	int writes = 0;
	for (int t = 0; t < 5; ++t)
		if (EngineTick(e, c, cfg, 4 + t, keys).write_yaw) ++writes;
	check(writes == 0, "rearm: and stays idle");
	// Reset() clears it too.
	c.Rearm();
	c.Reset();
	EngineTick(e, c, cfg, 2, keys);
	check(!EngineTick(e, c, cfg, 3, keys).write_yaw, "rearm: Reset() clears the free state");
}

// A run from rest in the air: `rearm` re-arms the controller before the first tick (else the bot stays idle and
// the keys are held straight). Speeds after 26, 40, 50 and 100 ticks.
struct AirRun { float v26, v40, v50, v100; unsigned kicks; int writes, mismatch_flags; JumpStats stats; bool summary; };

static AirRun RunAir(unsigned bits, unsigned keys, int side_override, bool rearm, int ticks)
{
	AirRun r;
	memset(&r, 0, sizeof(r));
	Settings cfg = DefaultSettings();
	cfg.side_override = side_override;
	Controller c;
	Engine e;
	EngineInitAir(e, bits);
	if (rearm) c.Rearm();
	for (int t = 0; t < ticks; ++t)
	{
		Output o = EngineTick(e, c, cfg, 2 + t, keys);
		if (o.write_yaw) ++r.writes;
		if (o.model_yaw_mismatch) ++r.mismatch_flags;
		if (t + 1 == 26) r.v26 = HSpeed(e.body.v);
		if (t + 1 == 40) r.v40 = HSpeed(e.body.v);
		if (t + 1 == 50) r.v50 = HSpeed(e.body.v);
		if (t + 1 == 100) r.v100 = HSpeed(e.body.v);
	}
	r.kicks = e.kicks;
	Output f = c.Finish();
	r.summary = f.summary;
	r.stats = f.stats;
	return r;
}

static void test_free_run()
{
	char buf[256];
	AirRun bot = RunAir(0, kFwd, 0, true, 100);
	AirRun hold = RunAir(0, kFwd, 0, false, 100);
	sprintf(buf, "free run: %.3f m/s after 50 ticks (above 4.3; reference 4.71), %.3f after 100 (above 7.2; reference 7.68)", bot.v50, bot.v100);
	check(bot.v50 > 4.3f && bot.v100 > 7.2f, buf);
	// The reference model has no dead band. Here SetAcceleration keeps the latched vector on every other tick
	// while the model turns near a diagonal (a 3.6 degree turn moves each component by less than 0.05), and on
	// tick 26 of this run that costs the one kick the reference keeps; the controller predicts it.
	sprintf(buf, "free run: the kick on 99 of the 100 ticks or more (%u), as predicted (%u)", bot.kicks, bot.stats.kicks);
	check(bot.kicks >= 99 && bot.kicks == bot.stats.kicks, buf);
	sprintf(buf, "free run: the yaw is written on every tick (%d)", bot.writes);
	check(bot.writes == 100, buf);
	sprintf(buf, "free run: no self-check mismatch (%u/%u, flags %d, verr %.2e)", bot.stats.mismatch_a, bot.stats.mismatch_b, bot.mismatch_flags, bot.stats.verr);
	check(bot.summary && bot.stats.mismatch_a == 0 && bot.stats.mismatch_b == 0 && bot.mismatch_flags == 0 && bot.stats.verr <= 1e-4f, buf);
	sprintf(buf, "free run: speeds 26/40 ticks %.3f / %.3f (reference 3.13 / 4.20)", bot.v26, bot.v40);
	check(true, buf);
	sprintf(buf, "straight hold: %.3f m/s after 100 ticks (below 2.9; reference 2.85), no yaw write (%d)", hold.v100, hold.writes);
	check(hold.v100 < 2.9f && hold.writes == 0, buf);
	sprintf(buf, "straight hold: speeds 26/40/50 ticks %.3f / %.3f / %.3f (reference 2.78 / 2.79 / 2.80)", hold.v26, hold.v40, hold.v50);
	check(true, buf);
}

static void test_latched_run_from_rest()
{
	char buf[256];
	AirRun r = RunAir(kBack, kFwd | kRight, 2, true, 40);
	sprintf(buf, "latched run from rest: %.3f m/s after 40 ticks (above 3.8), writes %d", r.v40, r.writes);
	check(r.v40 > 3.8f && r.writes == 40, buf);
	sprintf(buf, "latched run from rest: no self-check mismatch (%u/%u, flags %d, verr %.2e)", r.stats.mismatch_a, r.stats.mismatch_b, r.mismatch_flags, r.stats.verr);
	check(r.summary && r.stats.mismatch_a == 0 && r.stats.mismatch_b == 0 && r.mismatch_flags == 0 && r.stats.verr <= 1e-4f, buf);
}

static void test_model_yaw_self_check()
{
	char buf[256];
	Settings cfg = DefaultSettings();
	Controller c;
	Engine e;
	EngineInitAir(e, 0);
	c.Rearm();
	int flags = 0, flag_tick = -1;
	for (int t = 0; t < 60; ++t)
	{
		// The model yaw read on ticks 20 and 40 is 0.01 rad off what the controller predicted.
		if (t == 20 || t == 40) e.model_yaw += 0.01f;
		Output o = EngineTick(e, c, cfg, 2 + t, kFwd);
		if (o.model_yaw_mismatch) { ++flags; if (flag_tick < 0) flag_tick = t; }
	}
	Output f = c.Finish();
	sprintf(buf, "self-check: a model yaw 0.01 rad off sets the mismatch flag once per jump (flags %d, first on tick %d)", flags, flag_tick);
	check(flags == 1 && flag_tick == 20, buf);
	sprintf(buf, "self-check: both counted in mismatch_a (%u)", f.stats.mismatch_a);
	check(f.summary && f.stats.mismatch_a == 2, buf);
}

// The free regime's rollout turns the model yaw by the whole actor update: one update spans n_steps physics
// steps, so a turn moves 2 pi * dt * n_steps per update (3.6 degrees at N = 1, 7.2 degrees at N = 2).
static void test_free_rollout_n_steps()
{
	char buf[256];
	const Params P = DefaultParams();
	State st;
	st.p = MakeVec3(0.f, 0.f, 0.f);
	st.v = MakeVec3(0.f, 0.f, 0.f);
	st.drag = MakeVec3(0.f, 0.f, 0.f);
	st.p0 = st.p;
	const Vec3 latched = MakeVec3(0.f, 0.f, 0.f);
	for (int n = 1; n <= 2; ++n)
	{
		float torso = 0.f, nm = 0.f;
		FreeRollout(st, latched, kFwd, 0.f, 0.f, kPi / 2.f, true, kPi / 2.f, n, 1, P, &torso, &nm);
		const float want = kTwoPi * 0.01f * (float)n;
		sprintf(buf, "FreeRollout: n_steps %d turns the model yaw by 2 pi * dt * n_steps (want %.6f got %.6f)", n, want, nm);
		check(fabsf(nm - want) < 1e-5f, buf);
	}
	// The net turn out parameter sums the wrapped change of every update: the no-turn policy (offset 0) lets a
	// turn in progress of 1 rad finish after 16 updates of 2 pi * dt, so a 20-tick rollout turns by the radian.
	float torso = 0.f, nm = 0.f, turn = 0.f;
	FreeRollout(st, latched, kFwd, 0.f, 0.f, 1.f, true, 0.f, 1, 20, P, &torso, &nm, &turn);
	sprintf(buf, "FreeRollout: the net turn of a finished 1 rad turn is 1 rad (got %.6f)", turn);
	check(fabsf(turn - 1.f) < 1e-5f, buf);
	FreeRollout(st, latched, kFwd, 0.f, 0.1f, kTwoPi - 0.9f, true, 0.f, 1, 20, P, &torso, &nm, &turn);
	sprintf(buf, "FreeRollout: a turn across the 0/2pi seam counts -1 rad, not +2pi - 1 (got %.6f)", turn);
	check(fabsf(turn + 1.f) < 1e-4f, buf);
}

// A lift exit in the free regime as the scratch model of the 2026-12-04 spec section 7 sets it up (sim3.cpp):
// the lift held W latched at the model yaw of the camera `prev_cam_deg`; on the update before the exit a yaw()
// writes `new_cam_deg`, and without a movement bit the model yaw follows it only by the 45 degree rule (a change
// of more than 45 degrees starts a turn). The body is at rest in the air; the controller is re-armed.
struct ExitRun { float h0, h60, h100, v60, v100; JumpStats stats; bool summary; int side60; };

static void EngineInitExit(Engine& e, float prev_cam_deg, float new_cam_deg)
{
	EngineInitAir(e, 0);
	e.model_yaw = AngleNormalize(-prev_cam_deg * kPi / 180.f);
	e.model_yaw_dest = e.model_yaw;
	e.cam_yaw = AngleWrap(new_cam_deg * kPi / 180.f);
	KeyVector(kFwd, e.model_yaw, 0.f, e.latched);
	bool turning = (e.mstate & kTurn) != 0;
	ModelYawStep(e.model_yaw, e.model_yaw_dest, turning, -e.cam_yaw, e.P.dt);
	if (turning) e.mstate |= kTurn;
	else e.mstate &= ~kTurn;
	e.body.p = V(0.f, 50.f, 0.f);
}

static ExitRun RunExit(float prev_cam_deg, float new_cam_deg, unsigned keys, int side_override)
{
	ExitRun r;
	memset(&r, 0, sizeof(r));
	Settings cfg = DefaultSettings();
	cfg.side_override = side_override;
	Controller c;
	Engine e;
	EngineInitExit(e, prev_cam_deg, new_cam_deg);
	// The start heading: the direction the held keys give at the model yaw of the exit (the first tick latches it).
	Vec3 kv;
	KeyVector(keys, e.model_yaw, 0.f, kv);
	r.h0 = DirAngle(kv) * 180.f / kPi;
	c.Rearm();
	for (int t = 0; t < 100; ++t)
	{
		EngineTick(e, c, cfg, 2 + t, keys);
		if (t + 1 == 60)
		{
			r.h60 = DirAngle(e.body.v) * 180.f / kPi;
			r.v60 = HSpeed(e.body.v);
			r.side60 = c.CurrentSide();
		}
	}
	r.h100 = DirAngle(e.body.v) * 180.f / kPi;
	r.v100 = HSpeed(e.body.v);
	Output f = c.Finish();
	r.summary = f.summary;
	r.stats = f.stats;
	return r;
}

static float WrapDeg(float a)
{
	while (a > 180.f) a -= 360.f;
	while (a < -180.f) a += 360.f;
	return a;
}

// Spec 2026-12-04 section 7: after a lift exit (re-armed, no latched bit) tas_strafebot_side 1 and 2 give
// mirrored spirals. The start camera is -150 degrees, the keys W+A, nothing turns at the start.
static void test_free_side_mirror()
{
	char buf[320];
	const ExitRun l = RunExit(-150.f, -150.f, kFwd | kLeft, 1);
	const ExitRun r = RunExit(-150.f, -150.f, kFwd | kLeft, 2);
	const float dl = WrapDeg(l.h60 - l.h0);
	const float dr = WrapDeg(r.h60 - r.h0);
	sprintf(buf, "free side mirror: side 1 turns %.2f deg, side 2 %.2f deg after 60 ticks from %.2f (mirrored within 0.5)",
		dl, dr, l.h0);
	check(fabsf(dl + dr) < 0.5f && dl * dr < 0.f && fabsf(dl) > 10.f, buf);
	sprintf(buf, "free side mirror: speeds after 60 ticks %.3f / %.3f (at least 5.15)", l.v60, r.v60);
	check(l.v60 >= 5.15f && r.v60 >= 5.15f, buf);
	sprintf(buf, "free side mirror: the summary and CurrentSide report the forced side (side 1: %d/%d, side 2: %d/%d)",
		l.stats.side, l.side60, r.stats.side, r.side60);
	check(l.summary && r.summary && l.stats.side == -1 && l.side60 == -1 && r.stats.side == 1 && r.side60 == 1, buf);
	sprintf(buf, "free side mirror: no self-check mismatch (side 1 %u/%u, side 2 %u/%u)",
		l.stats.mismatch_a, l.stats.mismatch_b, r.stats.mismatch_a, r.stats.mismatch_b);
	check(l.stats.mismatch_a == 0 && l.stats.mismatch_b == 0 && r.stats.mismatch_a == 0 && r.stats.mismatch_b == 0, buf);
}

// The user's Sarcophagus case: the lift camera -173.604, yaw(6.74) on the update before the exit starts a model
// turn without a movement bit. Side 1 ends turning one way, side 2 the other, at the scratch run's headings after
// 60 ticks (42.07 and -118.97 degrees; the scrape's "42.1 and -119.0" are 60-tick values).
static void test_free_side_turn_in_progress()
{
	char buf[320];
	const ExitRun l = RunExit(-173.604f, 6.74f, kFwd | kLeft, 1);
	const ExitRun r = RunExit(-173.604f, 6.74f, kFwd | kLeft, 2);
	sprintf(buf, "free side, turn in progress: side 1 heading %.2f deg after 60 ticks (scratch 42.07), side 2 %.2f (scratch -118.97)",
		l.h60, r.h60);
	check(fabsf(WrapDeg(l.h60 - 42.07f)) < 3.f && fabsf(WrapDeg(r.h60 - -118.97f)) < 3.f, buf);
	sprintf(buf, "free side, turn in progress: after 100 ticks %.2f / %.2f deg (scratch 1.11 / -78.16), speeds %.3f / %.3f",
		l.h100, r.h100, l.v100, r.v100);
	check(fabsf(WrapDeg(l.h100 - 1.11f)) < 3.f && fabsf(WrapDeg(r.h100 - -78.16f)) < 3.f, buf);
	sprintf(buf, "free side, turn in progress: the summary reports the forced side (side 1: %d, side 2: %d)", l.stats.side, r.stats.side);
	check(l.stats.side == -1 && r.stats.side == 1, buf);
	sprintf(buf, "free side, turn in progress: no self-check mismatch (side 1 %u/%u, side 2 %u/%u)",
		l.stats.mismatch_a, l.stats.mismatch_b, r.stats.mismatch_a, r.stats.mismatch_b);
	check(l.stats.mismatch_a == 0 && l.stats.mismatch_b == 0 && r.stats.mismatch_a == 0 && r.stats.mismatch_b == 0, buf);
}

// Side 0 (auto) keeps today's free-regime rule bit-exactly: the free run of test_free_run and two exits with W+A
// give the float bit patterns recorded before the side constraint existed (commit b56987fa).
static unsigned FloatBits(float f)
{
	unsigned u;
	memcpy(&u, &f, sizeof(u));
	return u;
}

static void test_free_side_auto_unchanged()
{
	char buf[320];
	const AirRun bot = RunAir(0, kFwd, 0, true, 100);
	sprintf(buf, "free side auto: free run speeds 26/40/50/100 %.6f %.6f %.6f %.6f, kicks %u, bit-exact as before",
		bot.v26, bot.v40, bot.v50, bot.v100, bot.kicks);
	check(FloatBits(bot.v26) == 0x4048f98du && FloatBits(bot.v40) == 0x4082879bu && FloatBits(bot.v50) == 0x4093950eu &&
		FloatBits(bot.v100) == 0x40f4fb0fu && bot.kicks == 99, buf);
	const ExitRun a = RunExit(-150.f, -150.f, kFwd | kLeft, 0);
	sprintf(buf, "free side auto: exit at -150, heading/speed after 60 ticks %.4f / %.6f, after 100 %.4f / %.6f, bit-exact as before",
		a.h60, a.v60, a.h100, a.v100);
	check(FloatBits(a.h60) == 0x42cb4426u && FloatBits(a.v60) == 0x40a8c9f4u && FloatBits(a.h100) == 0x4278bc20u &&
		FloatBits(a.v100) == 0x40f79394u, buf);
	const ExitRun b = RunExit(-173.604f, 6.74f, kFwd | kLeft, 0);
	sprintf(buf, "free side auto: exit with yaw(6.74), heading/speed after 60 ticks %.4f / %.6f, after 100 %.4f / %.6f, bit-exact as before",
		b.h60, b.v60, b.h100, b.v100);
	check(FloatBits(b.h60) == 0x42a31d74u && FloatBits(b.v60) == 0x40a637c8u && FloatBits(b.h100) == 0x4226a27eu &&
		FloatBits(b.v100) == 0x40f579ecu, buf);
	sprintf(buf, "free side auto: the summary reports the side actually turned (heading %.2f to %.2f deg: side %d, want %d)",
		a.h0, a.h100, a.stats.side, WrapDeg(a.h100 - a.h0) < 0.f ? -1 : 1);
	check(a.summary && a.stats.side == (WrapDeg(a.h100 - a.h0) < 0.f ? -1 : 1), buf);
}

int main()
{
	test_keyvector_all_combinations();
	test_accepts_predicate();
	test_band_edge();
	test_wrap_to_negative();
	test_optimum_cases();
	test_step_hand_computed();
	test_step_speed_cap();
	test_synthetic_sprint_jump();
	test_long_fall_cap_ends_the_gain();
	test_heading_invariance();
	test_controller_idle_without_move_bits();
	test_controller_key_change_mid_jump();
	test_controller_summary_once_on_disable();
	test_controller_summary_on_landing();
	test_controller_n2_lost_kicks_logged();
	test_no_front_back();
	test_model_yaw_step();
	test_rearm();
	test_free_run();
	test_latched_run_from_rest();
	test_model_yaw_self_check();
	test_free_rollout_n_steps();
	test_free_side_auto_unchanged();
	test_free_side_mirror();
	test_free_side_turn_in_progress();
	printf(g_fail ? "FAILED\n" : "all ok\n");
	return g_fail;
}
