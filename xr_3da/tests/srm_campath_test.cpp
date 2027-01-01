// Standalone test of xrGame/srm_ui/SrmCamPath (spec H.6, H.8, L.1). From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_campath_test /O2"
//   intermediate/srm_tests_bin/srm_campath_test/srm_campath_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".

#include <stdio.h>
#include <crtdbg.h>
#include <stdlib.h>
#include <float.h>
#include <math.h>
#include <locale.h>
#include <chrono>
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "xrGame/srm_ui/SrmCamPath.inl"

using namespace srmui;

static int g_fail = 0;
#define CHECK(cond) check((cond), #cond, __LINE__)
static bool check(bool ok, const char* what, int line)
{
	if (!ok && ++g_fail <= 40) printf("  FAIL line %d: %s\n", line, what);
	return ok;
}

// Reference values need more precision than the code under test may use.
struct SWide
{
	unsigned old;
	SWide()		{ old = _control87(0, 0); _control87(_PC_53, _MCW_PC); }
	~SWide()	{ _control87(old, _MCW_PC); }
};

static uint32_t g_rng = 0x12345678u;
static uint32_t rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static float range(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() >> 8) / 16777216.f; }

static const int64_t kSecond = 1000000;

static SCamKey key(float seconds, float x, float y, float z, float yaw = 0, float pitch = 0, float roll = 0, float fov = 90)
{
	SCamKey k = CamDefaultKey();
	k.t_us = (int64_t)(seconds * 1000 + 0.5f) * 1000;
	k.pos[0] = x; k.pos[1] = y; k.pos[2] = z;
	k.yaw = yaw; k.pitch = pitch; k.roll = roll; k.fov = fov;
	return k;
}
static SCamPath path_of(const SCamKey* k, int n, int curve = eCurveSmooth, bool ease = false)
{
	SCamPath p = CamDefaultPath();
	p.curve = curve; p.ease_ends = ease;
	p.key.assign(k, k + n);
	return p;
}
static float gap(const float a[3], const float b[3]) { return cam_detail::Distance(a, b); }
static bool basis_ok(const SCamPose& o)
{
	using namespace cam_detail;
	float c[3];
	Cross(o.top, o.dir, c);                                           // right = up x direction, as in the engine's camera
	return fabsf(Norm(o.dir) - 1) < 2e-6f && fabsf(Norm(o.top) - 1) < 2e-6f && fabsf(Norm(o.right) - 1) < 2e-6f && gap(c, o.right) < 3e-6f;
}

// What the target callback knows: an actor that moves and one puppet.
struct STargets : ICamTarget
{
	float actor[3], speed[3];                                         // actor: at time 0
	bool known;
	STargets() : known(true) { memset(actor, 0, sizeof(actor)); memset(speed, 0, sizeof(speed)); }
	bool At(int kind, const char* name, int ordinal, int64_t t_us, float out[3]) const
	{
		if (kind == eLookActor)
		{
			for (int a = 0; a < 3; ++a) out[a] = actor[a] + speed[a] * (float)t_us * 1e-6f;
			return known;
		}
		out[0] = 10; out[1] = 0; out[2] = 10;
		return kind == eLookPuppet && !strcmp(name, "actors\\hero:stalker") && ordinal == 2;
	}
};

static void aim(SCamKey& k, int kind, float weight = 1) { k.look_kind = kind; k.look_weight = weight; }

static void test_key_counts()
{
	CCamPath c;
	SCamPose o;
	SCamPath none = CamDefaultPath();
	none.anchor.pos[0] = 3; none.anchor.yaw = 90;
	CHECK(c.Build(none));
	c.Eval(5 * kSecond, 0, o);
	CHECK(o.mask == 0 && o.pos[0] == 3 && o.yaw_deg == 90 && o.fov_deg == 90 && fabsf(o.dir[0] - 1) < 1e-6f && basis_ok(o) && c.Length() == 0);

	const SCamKey one = key(0, 1, 2, 3, 30, 10, 5, 70);
	CHECK(c.Build(path_of(&one, 1)));
	for (int t = -2; t <= 2; ++t)
	{
		c.Eval(t * kSecond, 0, o);
		CHECK(o.pos[0] == 1 && o.pos[1] == 2 && o.pos[2] == 3 && o.yaw_deg == 30 && o.pitch_deg == 10 && o.roll_deg == 5 && o.fov_deg == 70 && basis_ok(o));
	}

	// Two keys: straight and even, with and without eased ends.
	const SCamKey two[2] = { key(0, 0, 0, 0, 0), key(4, 8, 0, 0, 90) };
	for (int curve = 0; curve < 2; ++curve)
	{
		CHECK(c.Build(path_of(two, 2, curve)));
		c.Eval(kSecond, 0, o);
		CHECK(fabsf(o.pos[0] - 2) < 1e-5f && o.pos[1] == 0 && fabsf(o.yaw_deg - 22.5f) < 1e-4f);
		CHECK(c.Build(path_of(two, 2, curve, true)));
		c.Eval(kSecond, 0, o);
		CHECK(fabsf(o.pos[0] - 8 * 0.15625f) < 1e-5f && fabsf(o.yaw_deg - 90 * 0.15625f) < 1e-4f);
		c.Eval(9 * kSecond, 0, o);
		CHECK(o.pos[0] == 8 && o.yaw_deg == 90);
	}

	const SCamKey three[3] = { key(0, 0, 0, 0), key(1, 10, 0, 0), key(3, 10, 0, 10) };
	CHECK(c.Build(path_of(three, 3)));
	c.Eval(kSecond / 2, 0, o);
	CHECK(o.pos[2] < -0.1f && c.Length() > 20.1f && c.Length() < 24); // it curves: swings out before the corner
	CHECK(c.Build(path_of(three, 3, eCurveLinear)));
	c.Eval(kSecond / 2, 0, o);
	CHECK(fabsf(o.pos[0] - 5) < 1e-5f && o.pos[2] == 0 && fabsf(c.Length() - 20) < 1e-5f);
}

static SCamPath random_path(int n, bool even)
{
	SCamPath p = CamDefaultPath();
	float t = 0;
	float at[3] = { range(-300, 300), range(-20, 20), range(-300, 300) };
	for (int i = 0; i < n; ++i)
	{
		const float yaw = range(-200, 200), pitch = range(-80, 80), roll = range(-400, 400), fov = range(20, 120);
		p.key.push_back(key(t, at[0], at[1], at[2], yaw, pitch, roll, fov));
		t += even ? 1 : range(0.1f, 6);
		for (int a = 0; a < 3; ++a) at[a] += range(-15, 15);
	}
	return p;
}

// One segment of the curve by the Barry-Goldman pyramid of the spec, in 53 bits.
static void pyramid(const double p[4][3], double u, double out[3])
{
	double t[4] = { 0, 0, 0, 0 };
	for (int i = 1; i < 4; ++i)
	{
		double d = 0;
		for (int a = 0; a < 3; ++a) d += (p[i][a] - p[i - 1][a]) * (p[i][a] - p[i - 1][a]);
		t[i] = t[i - 1] + sqrt(sqrt(d));
	}
	const double x = t[1] + (t[2] - t[1]) * u;
	for (int a = 0; a < 3; ++a)
	{
		double q[4] = { p[0][a], p[1][a], p[2][a], p[3][a] };
		for (int i = 0; i < 3; ++i) q[i] = ((t[i + 1] - x) * q[i] + (x - t[i]) * q[i + 1]) / (t[i + 1] - t[i]);
		for (int i = 0; i < 2; ++i) q[i] = ((t[i + 2] - x) * q[i] + (x - t[i]) * q[i + 1]) / (t[i + 2] - t[i]);
		out[a] = ((t[2] - x) * q[0] + (x - t[1]) * q[1]) / (t[2] - t[1]);
	}
}

static void test_curve_shape()
{
	double worst = 0;
	for (int round = 0; round < 40; ++round)
	{
		const SCamPath p = random_path(3 + round % 6, false);
		const int n = (int)p.key.size(), seg = round % (n - 1);
		CCamPath c;
		if (!CHECK(c.Build(p))) continue;
		const int64_t t0 = p.key[seg].t_us, t1 = p.key[seg + 1].t_us;
		for (int j = 1; j < 8; ++j)
		{
			const int64_t t = t0 + (t1 - t0) * j / 8;
			float got[3];
			c.Position(t, got);
			const float s = c.DistanceAt(t) - c.DistanceAt(t0);
			SWide wide;
			double q[4][3];
			for (int i = 0; i < 4; ++i) for (int a = 0; a < 3; ++a)
			{
				const int k = seg - 1 + i;
				if (k < 0) q[i][a] = 2 * (double)p.key[0].pos[a] - p.key[1].pos[a];
				else if (k >= n) q[i][a] = 2 * (double)p.key[n - 1].pos[a] - p.key[n - 2].pos[a];
				else q[i][a] = p.key[k].pos[a];
			}
			// The point of the reference curve at that distance.
			double last[3], at[3], walked = 0, off = 1;
			pyramid(q, 0, last);
			const int steps = 4000;
			for (int i = 1; i <= steps; ++i)
			{
				pyramid(q, (double)i / steps, at);
				double d = 0;
				for (int a = 0; a < 3; ++a) d += (at[a] - last[a]) * (at[a] - last[a]);
				d = sqrt(d);
				if (walked + d >= s)
				{
					off = 0;
					for (int a = 0; a < 3; ++a)
					{
						const double x = last[a] + (at[a] - last[a]) * (s - walked) / d;
						off += (x - got[a]) * (x - got[a]);
					}
					off = sqrt(off);
					break;
				}
				walked += d;
				memcpy(last, at, sizeof(last));
			}
			if (off > worst) worst = off;
		}
	}
	printf("  at most %.3f mm beside the reference curve\n", worst * 1000);
	CHECK(worst < 1e-3);
}

static void test_keys_are_met()
{
	for (int round = 0; round < 60; ++round)
	{
		SCamPath p = random_path(2 + round % 30, round & 1);
		p.curve = round % 3 == 2; p.ease_ends = (round & 4) != 0;
		CCamPath c;
		CHECK(c.Build(p));
		for (size_t i = 0; i < p.key.size(); ++i)
		{
			const SCamKey& k = p.key[i];
			SCamPose o;
			for (int side = -1; side <= 1; ++side)                    // also a microsecond before and after
			{
				c.Eval(k.t_us + side, 0, o);
				CHECK(gap(o.pos, k.pos) < 1e-3f && fabsf(o.yaw_deg - k.yaw) < 0.02f && fabsf(o.pitch_deg - k.pitch) < 0.02f);
				CHECK(fabsf(o.roll_deg - k.roll) < 0.02f && fabsf(o.fov_deg - k.fov) < 0.02f && basis_ok(o) && o.mask == eCamAll);
			}
			c.Eval(k.t_us, 0, o);
			CHECK(gap(o.pos, k.pos) == 0 && o.yaw_deg == k.yaw && o.roll_deg == k.roll && o.fov_deg == k.fov);
		}
		float last = -1;
		const int64_t end = p.key.back().t_us;
		for (int i = 0; i <= 5000; ++i)
		{
			const float d = c.DistanceAt(end * i / 5000);
			CHECK(d >= last);
			last = d;
		}
		CHECK(fabsf(last - c.Length()) < 1e-3f);
	}
}

// The speed over a short time around t, from the positions.
static float speed_at(const CCamPath& c, int64_t t, int64_t half)
{
	float a[3], b[3];
	c.Position(t - half, a); c.Position(t + half, b);
	return gap(a, b) / ((float)(2 * half) * 1e-6f);
}

static void test_speed_is_continuous()
{
	float worst_key = 0, worst_inside = 0;
	for (int round = 0; round < 60; ++round)
	{
		// Near the origin, so that the positions are fine enough to measure a speed.
		SCamPath p = random_path(4 + round % 8, false);
		for (size_t i = 0; i < p.key.size(); ++i) for (int a = 0; a < 3; ++a) p.key[i].pos[a] = (float)i * (a ? 1.f : 7.f) + range(-3, 3);
		CCamPath c;
		CHECK(c.Build(p));
		const int64_t half = 4000;
		for (size_t i = 1; i + 1 < p.key.size(); ++i)
		{
			// The speed may change quickly near a key: it is carried on to the key from both sides. A real step
			// shows at every distance; far off the curvature adds to it, close by the rounding of the positions.
			const int64_t t = p.key[i].t_us;
			float jump = 1;
			for (int64_t h = 250; h <= 4000; h *= 2)
			{
				const float before = (3 * speed_at(c, t - h, h) - speed_at(c, t - 3 * h, h)) / 2;
				const float after = (3 * speed_at(c, t + h, h) - speed_at(c, t + 3 * h, h)) / 2;
				const float j = fabsf(after - before) / before;
				if (j < jump) jump = j;
			}
			if (jump > worst_key) worst_key = jump;
		}
		// Between keys the speed of the positions is that of the distance. A straight read of the table fails here.
		for (int i = 1; i < 2000; ++i)
		{
			const int64_t t = p.key.back().t_us * i / 2000;
			const float along = (c.DistanceAt(t + half) - c.DistanceAt(t - half)) / ((float)(2 * half) * 1e-6f);
			const float off = along > 0.5f ? fabsf(speed_at(c, t, half) / along - 1) : 0;
			if (off > worst_inside) worst_inside = off;
		}
	}
	printf("  worst speed step at a key %.3f %%, between keys %.3f %% off\n", worst_key * 100, worst_inside * 100);
	CHECK(worst_key < 0.01f);
	CHECK(worst_inside < 0.003f);
}

static void test_turn_rate_uneven_keys()
{
	// Keys 0.2 s and 5 s apart: the turn rate has no jump at a key, in every angle channel.
	const SCamKey k[5] = { key(0, 0, 0, 0, 0, 0, 0, 60), key(0.2f, 1, 0, 0, 10, 5, 20, 62), key(5.2f, 2, 0, 0, 40, 30, 300, 80), key(5.5f, 3, 0, 0, 90, 35, 400, 81), key(9, 4, 0, 0, 100, 80, 720, 100) };
	CCamPath c;
	CHECK(c.Build(path_of(k, 5)));
	for (int i = 1; i < 4; ++i)
	{
		float v[4][5];                                                // each channel at the key and two steps to each side
		for (int s = 0; s < 5; ++s)
		{
			SCamPose o;
			c.Eval(k[i].t_us + (s - 2) * 4000, 0, o);
			v[0][s] = o.yaw_deg; v[1][s] = o.pitch_deg; v[2][s] = o.roll_deg; v[3][s] = o.fov_deg;
		}
		for (int j = 0; j < 4; ++j)
		{
			// The rates of both sides, carried on to the key, in degrees per 4 ms.
			const float before = (3 * (v[j][2] - v[j][1]) - (v[j][1] - v[j][0])) / 2, after = (3 * (v[j][3] - v[j][2]) - (v[j][4] - v[j][3])) / 2;
			CHECK(before > 0 && fabsf(after - before) < 0.01f * before + 2e-4f);
		}
	}
	// No overshoot: a channel stays between its neighbours.
	const SCamKey flat[4] = { key(0, 0, 0, 0, 0), key(1, 0, 0, 0, 0), key(1.1f, 0, 0, 0, 90), key(4, 0, 0, 0, 90) };
	CHECK(c.Build(path_of(flat, 4)));
	for (int i = 0; i <= 4000; ++i)
	{
		SCamPose o;
		c.Eval(i * 1000, 0, o);
		CHECK(o.yaw_deg >= 0 && o.yaw_deg <= 90);
	}
}

static void test_coincident_keys()
{
	// Arrive, turn on the spot for two seconds, go on.
	const SCamKey k[5] = { key(0, 0, 0, 0, 0), key(2, 10, 0, 0, 0), key(4, 10.0005f, 0, 0, 180), key(6, 10, 0, 10, 180), key(8, 0, 0, 10, 270) };
	CCamPath c;
	float at[3];
	for (int curve = 0; curve < 2; ++curve)
	{
		CHECK(c.Build(path_of(k, 5, curve)));
		SCamPose o;
		for (int64_t t = 2 * kSecond; t <= 4 * kSecond; t += 1000)
		{
			c.Eval(t, 0, o);
			CHECK(o.pos[0] == 10 && o.pos[1] == 0 && o.pos[2] == 0);
		}
		c.Eval(3 * kSecond, 0, o);
		CHECK(o.yaw_deg > 80 && o.yaw_deg < 100);
		if (curve == eCurveSmooth) CHECK(speed_at(c, 2 * kSecond - 1000, 1000) < 0.05f && speed_at(c, 4 * kSecond + 1000, 1000) < 0.05f);
		float last[3];
		c.Position(0, last);
		for (int64_t t = 0; t <= 8 * kSecond; t += 1000)              // no jump anywhere
		{
			c.Position(t, at);
			CHECK(gap(at, last) < 0.03f && cam_detail::Within3(at, 100));
			memcpy(last, at, sizeof(last));
		}
	}
	// All keys on one spot, and a path that goes there and back.
	const SCamKey spot[3] = { key(0, 1, 1, 1), key(1, 1, 1, 1, 50), key(2, 1, 1, 1, 60) };
	CHECK(c.Build(path_of(spot, 3)) && c.Length() == 0);
	c.Position(kSecond / 3, at);
	CHECK(at[0] == 1 && at[1] == 1 && at[2] == 1);
	const SCamKey back[3] = { key(0, 0, 0, 0), key(1, 10, 0, 0), key(2, 0, 0, 0) };
	CHECK(c.Build(path_of(back, 3)));
	float last = 0;
	for (int64_t t = 0; t <= 2 * kSecond; t += 1000)
	{
		c.Position(t, at);
		CHECK(cam_detail::Within3(at, 100) && fabsf(at[0] - last) < 0.03f && fabsf(at[2]) < 1e-4f);
		last = at[0];
	}
	c.Position(kSecond, at);
	CHECK(at[0] == 10);
	// Drifting keys, each 0.9 mm from the one before, do not become one point.
	SCamPath slow = CamDefaultPath();
	for (int i = 0; i < 100; ++i) slow.key.push_back(key((float)i, (float)i * 0.0009f, 0, 0));
	CHECK(c.Build(slow));
	for (int i = 0; i < 100; ++i) { c.Position(slow.key[i].t_us, at); CHECK(fabsf(at[0] - slow.key[i].pos[0]) < 0.001f); }
}

static void test_missing_channels()
{
	// Position on keys 0, 2, 4; direction on 1 and 3; fov on 2 only; no roll.
	SCamKey k[5] = { key(0, 0, 0, 0), key(1, 99, 99, 99, 10, 5), key(2, 10, 0, 0, 77, 77, 77, 50), key(3, 99, 99, 99, 30, 15), key(4, 20, 0, 0) };
	const uint32_t mask[5] = { eCamPos, eCamDir, eCamPos | eCamFov, eCamDir, eCamPos };
	for (int i = 0; i < 5; ++i) k[i].mask = mask[i];
	CCamPath c;
	SCamPose o;
	CHECK(c.Build(path_of(k, 5)));
	c.Eval(2 * kSecond, 0, o);
	CHECK(o.pos[0] == 10 && fabsf(o.yaw_deg - 20) < 1e-4f && fabsf(o.pitch_deg - 10) < 1e-4f && o.roll_deg == 0 && o.fov_deg == 50 && o.mask == (eCamPos | eCamDir | eCamFov));
	c.Eval(kSecond, 0, o);
	CHECK(fabsf(o.pos[0] - 5) < 1e-4f && o.pos[1] == 0 && o.yaw_deg == 10);
	c.Eval(0, 0, o);
	CHECK(o.yaw_deg == 10 && o.fov_deg == 50);
	c.Eval(4 * kSecond, 0, o);
	CHECK(o.yaw_deg == 30 && o.pos[0] == 20);
}

static void test_roll_and_basis()
{
	// Two full turns of roll, one of yaw.
	const SCamKey k[2] = { key(0, 0, 0, 0, 0, 0, 0), key(4, 0, 0, 0, 360, 0, 720) };
	CCamPath c;
	SCamPose o;
	CHECK(c.Build(path_of(k, 2)));
	c.Eval(kSecond, 0, o);
	CHECK(fabsf(o.roll_deg - 180) < 1e-3f && fabsf(o.yaw_deg - 90) < 1e-3f && o.top[1] < -0.9999f && fabsf(o.dir[0] - 1) < 1e-5f);
	c.Eval(2 * kSecond, 0, o);
	CHECK(fabsf(o.roll_deg - 360) < 1e-3f && o.top[1] > 0.9999f && o.dir[2] < -0.9999f && basis_ok(o));
	// Signs: yaw right is +x, pitch down, roll lifts the right side.
	const SCamKey s = key(0, 0, 0, 0, 0, 30, 0), r = key(0, 0, 0, 0, 0, 0, 90);
	CHECK(c.Build(path_of(&s, 1)));
	c.Eval(0, 0, o);
	CHECK(fabsf(o.dir[1] + 0.5f) < 1e-6f && o.right[0] == 1 && fabsf(o.top[2] - 0.5f) < 1e-6f);
	CHECK(c.Build(path_of(&r, 1)));
	c.Eval(0, 0, o);
	CHECK(o.right[1] > 0.99999f && o.top[0] < -0.99999f);
	// Over the top: pitch from 0 to 180 turns the picture without a flip.
	const SCamKey over[2] = { key(0, 0, 0, 0, 20, 0), key(1, 0, 0, 0, 20, 180) };
	CHECK(c.Build(path_of(over, 2)));
	SCamPose last;
	c.Eval(0, 0, last);
	for (int i = 1; i <= 1000; ++i)
	{
		c.Eval(i * 1000, 0, o);
		CHECK(basis_ok(o) && gap(o.top, last.top) < 0.004f && gap(o.right, last.right) < 1e-5f);
		last = o;
	}
}

static void test_blend_nearly_opposite()
{
	// On the sphere the angle follows the weight up to 179.9 degrees; above, the straight line stays near an end.
	const float a[3] = { 0, 0, 1 };
	const float apart[] = { 178.9f, 179.1f, 179.5f, 179.85f, 179.95f };
	for (int i = 0; i < 5; ++i) for (float w = 0.1f; w < 0.45f; w += 0.1f)
	{
		float b[3], out[3];
		cam_detail::DirectionOf(apart[i], 0, b);
		cam_detail::BlendDirections(a, b, w, out);
		const float angle = atan2f(out[0], out[2]) * 57.29578f;
		if (i < 4) CHECK(fabsf(angle - w * apart[i]) < 0.05f);
		else CHECK(angle < 1);
		CHECK(fabsf(cam_detail::Norm(out) - 1) < 1e-5f);
	}
}

static void test_look_at()
{
	STargets targets;
	targets.actor[0] = 10;
	SCamKey k[4] = { key(0, 0, 0, 0, 0), key(1, 0, 0, 0, 0), key(2, 0, 0, 0, 0), key(3, 0, 0, 0, 0) };
	aim(k[1], eLookActor); aim(k[2], eLookActor);
	CCamPath c;
	SCamPose o, last;
	CHECK(c.Build(path_of(k, 4)));
	c.Eval(0, &targets, o);
	CHECK(o.dir[2] == 1 && !o.target_missing);
	c.Eval(kSecond, &targets, o);
	CHECK(fabsf(o.dir[0] - 1) < 1e-6f && fabsf(o.yaw_deg - 90) < 1e-4f && basis_ok(o));
	c.Eval(3 * kSecond / 2, &targets, o);
	CHECK(fabsf(o.dir[0] - 1) < 1e-6f);
	// The blend runs on the sphere without a jump.
	c.Eval(0, &targets, last);
	for (int64_t t = 1000; t <= 3 * kSecond; t += 1000)
	{
		c.Eval(t, &targets, o);
		CHECK(basis_ok(o) && gap(o.dir, last.dir) < 0.005f && gap(o.top, last.top) < 0.005f);
		last = o;
	}
	// Half the weight is half the angle.
	SCamKey half = key(0, 0, 0, 0, 0);
	aim(half, eLookActor, 0.5f);
	CHECK(c.Build(path_of(&half, 1)));
	c.Eval(0, &targets, o);
	CHECK(fabsf(o.yaw_deg - 45) < 1e-4f && fabsf(o.pitch_deg) < 1e-4f);
	// A quarter of the weight is a quarter of the angle, also near the opposite direction.
	half = key(0, 0, 0, 0, -60);
	aim(half, eLookActor, 0.25f);
	CHECK(c.Build(path_of(&half, 1)));
	c.Eval(0, &targets, o);
	CHECK(fabsf(o.yaw_deg + 22.5f) < 1e-3f);
	// An offset, world axes; a moving target; the target still counts after the last key.
	SCamKey one = key(0, 0, 0, 0, 45);
	aim(one, eLookActor);
	one.look_offset[1] = 10;
	targets.speed[2] = 1;
	CHECK(c.Build(path_of(&one, 1)));
	c.Eval(10 * kSecond, &targets, o);
	for (int a = 0; a < 3; ++a) CHECK(fabsf(o.dir[a] - 0.57735f) < 1e-4f);
	// Not known: the keyed direction, and it is said.
	targets.known = false;
	c.Eval(0, &targets, o);
	CHECK(o.target_missing && fabsf(o.yaw_deg - 45) < 1e-4f);
	c.Eval(0, 0, o);
	CHECK(o.target_missing && fabsf(o.yaw_deg - 45) < 1e-4f);
	// From one target to another with no jump, also when one of them is not known.
	targets.speed[2] = 0;
	SCamKey m[3] = { key(0, 0, 0, 0, 0), key(1, 0, 0, 0, 0), key(2, 0, 0, 0, 0) };
	aim(m[0], eLookActor); aim(m[1], eLookPuppet); aim(m[2], eLookPoint);
	strcpy_s(m[1].look_name, "actors\\hero:stalker"); m[1].look_ordinal = 2;
	m[2].look_point[0] = -10; m[2].look_point[1] = 3; m[2].look_point[2] = 10;
	for (int pass = 0; pass < 3; ++pass)
	{
		targets.known = pass != 1;
		if (pass == 2) m[1].look_ordinal = 3;
		CHECK(c.Build(path_of(m, 3)));
		c.Eval(0, &targets, last);
		CHECK(last.target_missing == (pass == 1));
		for (int64_t t = 1000; t <= 2 * kSecond; t += 1000)
		{
			c.Eval(t, &targets, o);
			CHECK(basis_ok(o) && gap(o.dir, last.dir) < 0.01f);
			last = o;
		}
		CHECK(fabsf(o.dir[0] + 0.6917f) < 1e-3f);
	}
	// Opposite directions, and a camera that stands on its target.
	SCamKey q[2] = { key(0, 0, 0, 0, 270), key(1, 0, 0, 0, 270) };
	aim(q[0], eLookActor, 0); aim(q[1], eLookActor, 1);
	targets.known = true;
	CHECK(c.Build(path_of(q, 2)));
	for (int i = 0; i <= 1000; ++i) { c.Eval(i * 1000, &targets, o); CHECK(basis_ok(o)); }
	targets.actor[0] = 0;
	c.Eval(kSecond, &targets, o);
	CHECK(basis_ok(o) && fabsf(o.yaw_deg - 270) < 1e-4f);
}

// The largest change of the right vector in 0.25 ms during the first two seconds.
static float worst_turn(const CCamPath& c, const STargets& targets, float* yaw_at_end)
{
	SCamPose last, o;
	float worst = 0;
	c.Eval(0, &targets, last);
	for (int64_t t = 250; t <= 2 * kSecond; t += 250)
	{
		c.Eval(t, &targets, o);
		if (!basis_ok(o)) return 9;
		const float d = gap(o.right, last.right);
		if (d > worst) worst = d;
		last = o;
	}
	*yaw_at_end = o.yaw_deg;
	return worst;
}

// The largest jump of the picture up to a time: a large step of 1 ms is halved down to 1 us, so that a quick
// turn does not count.
static float worst_jump(const CCamPath& c, const STargets& targets, int64_t end)
{
	SCamPose a, b, m;
	float worst = 0;
	c.Eval(0, &targets, a);
	for (int64_t t = 1000; t <= end; t += 1000, a = b)
	{
		c.Eval(t, &targets, b);
		SCamPose lo = a, hi = b;
		for (int64_t from = t - 1000, to = t; gap(lo.top, hi.top) + gap(lo.right, hi.right) > 0.02f; )
		{
			if (to - from == 1) { worst = std::max(worst, gap(lo.top, hi.top) + gap(lo.right, hi.right)); break; }
			const int64_t mid = (from + to) / 2;
			c.Eval(mid, &targets, m);
			if (gap(lo.top, m.top) + gap(lo.right, m.right) > gap(m.top, hi.top) + gap(m.right, hi.right)) { to = mid; hi = m; }
			else { from = mid; lo = m; }
		}
	}
	return worst;
}

// A steep key that does not look at the target, beside keys that do: the key shows its own yaw, and the
// picture is the same 1 us beside it.
static void test_steep_key_beside_look_at()
{
	STargets targets;
	CCamPath c;
	SCamPose o, before, after;
	const float pitches[] = { 88, 89, 90, -89 };
	for (int i = 0; i < 4; ++i) for (int sides = 1; sides <= 3; ++sides) for (int missing = 0; missing < 2; ++missing)
	{
		// sides: look-at before the key, after it, on both sides. missing: the key looks at a target that is not known.
		SCamKey k[3] = { key(0, 0, 5, -10, 0, 20), key(2.0071f, 1, 5, 2, 45, pitches[i]), key(3, 4, 5, 8, 100, 20) };
		k[1].t_us += 133;
		if (sides & 1) aim(k[0], eLookActor);
		if (sides & 2) aim(k[2], eLookActor);
		if (missing) { aim(k[1], eLookPuppet); strcpy_s(k[1].look_name, "gone"); }
		CHECK(c.Build(path_of(k, 3)));
		c.Eval(k[1].t_us, &targets, o);
		c.Eval(k[1].t_us - 1, &targets, before);
		c.Eval(k[1].t_us + 1, &targets, after);
		CHECK(fabsf(o.yaw_deg - 45) < 1e-4f && o.target_missing == (missing != 0));
		CHECK(gap(o.right, before.right) < 1e-3f && gap(o.right, after.right) < 1e-3f);
		CHECK(gap(o.top, before.top) < 1e-3f && gap(o.top, after.top) < 1e-3f);
		CHECK(worst_jump(c, targets, 3 * kSecond) < 0.02f);
	}
	for (int round = 0; round < 200; ++round)
	{
		SCamKey k[3];
		float t = 0;
		for (int i = 0; i < 3; ++i, t += range(0.2f, 2)) k[i] = key(t, range(-8, 8), range(2, 8), range(-8, 8), range(-180, 180), range(-20, 80));
		k[1].pitch = range(87.5f, 90);
		if (round % 3 != 1) aim(k[0], eLookActor);
		if (round % 3 != 2) aim(k[2], eLookActor);
		CHECK(c.Build(path_of(k, 3)));
		CHECK(worst_jump(c, targets, k[2].t_us) < 0.02f);
	}
}

static void test_vertical_look_at_pass()
{
	// The camera flies over the actor at 5 m height and 10 m/s and looks at him. Inside the cone of 2.6
	// degrees the yaw turns by 180 degrees in 45 ms, smoothly; without the rule it flips in one frame.
	STargets targets;
	SCamKey k[2] = { key(0, 0, 5, -10, 0), key(2, 0, 5, 10, 0) };
	aim(k[0], eLookActor); aim(k[1], eLookActor);
	CCamPath c;
	SCamPose o;
	float end = 0;
	const float side[] = { 0, 1e-4f, -1e-4f, 0.01f, -0.01f, 0.1f, -0.1f, 0.2f };
	for (int i = 0; i < 8; ++i)
	{
		k[0].pos[0] = k[1].pos[0] = side[i];
		CHECK(c.Build(path_of(k, 2)));
		const float worst = worst_turn(c, targets, &end);
		printf("  %7.4f m beside: largest step in 0.25 ms %.2f degrees\n", side[i], worst * 57.3f);
		CHECK(worst < 0.04f);
		CHECK(fabsf(fabsf(end) - 180) < 3);
	}
	for (float off = -0.5f; off <= 0.5f; off += 0.125f) CHECK(fabsf(cam_detail::StableTurn(350, 170 + off) - 180 - off) < 1e-3f);
	// Exactly over him from any side, far from the origin: the half turn keeps its sense, whatever the rounding
	// of the positions does.
	targets.actor[0] = 300; targets.actor[2] = -200;
	for (int i = 0; i < 60; ++i)
	{
		const float x = range(-10, 10), z = range(-10, 10);
		k[0].pos[0] = 300 + x; k[0].pos[2] = -200 + z; k[1].pos[0] = 300 - x; k[1].pos[2] = -200 - z;
		k[0].yaw = k[1].yaw = range(-180, 180);
		CHECK(c.Build(path_of(k, 2)));
		CHECK(worst_turn(c, targets, &end) < 0.06f);
	}
	targets.actor[0] = targets.actor[2] = 0;
	// Into the cone and out on the same side: the yaw is frozen.
	SCamKey back[3] = { key(0, 0, 5, -2, 0), key(1, 0, 5, -0.1f, 0), key(2, 0, 5, -2, 0) };
	for (int i = 0; i < 3; ++i) aim(back[i], eLookActor);
	CHECK(c.Build(path_of(back, 3)));
	for (int64_t t = 0; t <= 2 * kSecond; t += 1000) { c.Eval(t, &targets, o); CHECK(fabsf(o.yaw_deg) < 0.01f); }
	// A long stay above him: the yaw channel turns the picture, in and out without a jump.
	SCamKey stay[4] = { key(0, 0, 5, -5, 0), key(0.5f, 0, 5, 0, 0), key(1.5f, 0, 5, 0, 60), key(2, 5, 5, 0, 60) };
	for (int i = 0; i < 4; ++i) aim(stay[i], eLookActor);
	CHECK(c.Build(path_of(stay, 4)));
	CHECK(worst_turn(c, targets, &end) < 0.04f);
	c.Eval(kSecond, &targets, o);
	CHECK(o.dir[1] < -0.9999f && fabsf(o.yaw_deg - 30) < 0.5f);
	CHECK(fabsf(end + 90) < 0.01f);
	// The yaw channel turns quickly just before the view leaves the cone: the way back keeps its sense.
	SCamKey quick[5] = { key(0, 0, 5, -5, 0), key(0.5f, 0, 5, 0, 0), key(1.5f, 0, 5, 0, 40), key(1.7f, 0.15f, 5, 0, 120), key(2.5f, 5, 5, 0, 120) };
	for (int i = 0; i < 5; ++i) aim(quick[i], eLookActor);
	CCamPath q;
	CHECK(q.Build(path_of(quick, 5)));
	CHECK(worst_jump(q, targets, 5 * kSecond / 2) < 0.02f);
	// The view leaves the cone for 11 ms. Between two steps of the time grid the picture stays in the passage; on
	// a step, or with a direction key there, it is two passages.
	SCamKey dip[3] = { key(0, 0.1f, 5, 0, 30), key(1.01f, 0.2245f, 5, 0), key(2, 0.1f, 5, 0, 30) };
	for (int i = 0; i < 3; ++i) aim(dip[i], eLookActor);
	for (int i = 0; i < 3; ++i)
	{
		if (i == 1) dip[1].t_us = kSecond;
		dip[1].mask = i < 2 ? eCamPos : eCamPos | eCamDir;
		if (i == 2) { dip[1].t_us = 1010000; dip[1].yaw = 30; }
		CHECK(q.Build(path_of(dip, 3, eCurveLinear)));
		q.Eval(dip[1].t_us, &targets, o);
		CHECK(fabsf(o.dir[1]) < 0.999f && basis_ok(o) && (i == 0 || fabsf(fabsf(o.yaw_deg) - 90) < 0.1f));
		CHECK(worst_jump(q, targets, 2 * kSecond) < 0.02f);
	}
	// The same times asked in another order give the same bits.
	SCamPose a[40], b;
	for (int i = 0; i < 40; ++i) c.Eval(i * 50000, &targets, a[i]);
	for (int i = 39; i >= 0; --i)
	{
		c.Eval(i * 50000, &targets, b);
		CHECK(!memcmp(a[i].top, b.top, sizeof(b.top)) && !memcmp(a[i].pos, b.pos, sizeof(b.pos)) && a[i].yaw_deg == b.yaw_deg);
	}
}

static void test_set_key()
{
	SCamPath p = CamDefaultPath();
	SCamPose pose;
	memset(&pose, 0, sizeof(pose));
	pose.fov_deg = 75; pose.yaw_deg = 350; pose.pos[0] = 1;
	CHECK(CamSetKey(p, 5 * kSecond, pose, eCamAll) == 0 && p.key[0].yaw == 350 && p.key[0].fov == 75);
	CHECK(CamRebase(p) == 5 * kSecond && p.key[0].t_us == 0);
	pose.yaw_deg = 10;                                                // the shorter way
	CHECK(CamSetKey(p, 2 * kSecond, pose, eCamAll) == 1 && p.key[1].yaw == 370);
	pose.yaw_deg = 100;
	CHECK(CamSetKey(p, 4 * kSecond, pose, eCamAll) == 2 && p.key[2].yaw == 460);
	pose.yaw_deg = 200;                                               // overwrites: a key less than 1 ms away
	CHECK(CamSetKey(p, 4 * kSecond - 999, pose, eCamDir) == 2 && p.key.size() == 3 && p.key[2].yaw == 200 && p.key[2].t_us == 4 * kSecond);
	// Before the first one: a negative time until CamRebase.
	pose.yaw_deg = -20;
	CHECK(CamSetKey(p, -kSecond, pose, eCamAll) == 0 && p.key[0].yaw == 340 && p.key[0].t_us == -kSecond);
	CHECK(CamRebase(p) == -kSecond && p.key[1].t_us == kSecond);

	// A key in the middle that is set far away: the later keys follow by whole turns.
	const SCamKey k[4] = { key(0, 0, 0, 0, 0), key(1, 0, 0, 0, 90), key(2, 0, 0, 0, 170), key(3, 0, 0, 0, 260) };
	p = path_of(k, 4);
	pose.yaw_deg = -100;
	CHECK(CamSetKey(p, kSecond, pose, eCamDir) == 1 && p.key[1].yaw == -100 && p.key[2].yaw == -190 && p.key[3].yaw == -100);
	// A typed full turn is kept, for an overwritten key and for a new one, with a look-at too.
	for (int pass = 0; pass < 2; ++pass)
	{
		SCamKey turn[3] = { key(0, 0, 0, 0, 0), key(1, 0, 0, 0, 360), key(2, 0, 0, 0, 370) };
		if (pass) for (int i = 0; i < 3; ++i) aim(turn[i], eLookPoint);
		p = path_of(turn, 3);
		pose.yaw_deg = 5;
		CHECK(CamSetKey(p, kSecond, pose, eCamDir) == 1 && p.key[1].yaw == 365 && p.key[2].yaw == 370);
		pose.yaw_deg = -170;                                          // the path is near 235 there
		CHECK(CamSetKey(p, kSecond / 2, pose, eCamDir) == 1 && p.key[1].yaw == 190 && p.key[2].yaw == 365);
	}
	// Roll is taken as it is.
	pose.roll_deg = 725;
	CHECK(CamSetKey(p, 3 * kSecond, pose, eCamRoll) == 4 && p.key[4].roll == 725 && p.key[4].mask == eCamRoll);

	// Between two looks at the actor the new key looks too.
	SCamKey look[2] = { key(0, 0, 0, 0), key(2, 0, 0, 0) };
	aim(look[0], eLookActor); aim(look[1], eLookActor);
	look[1].look_offset[1] = 2;
	p = path_of(look, 2);
	CHECK(CamSetKey(p, kSecond, pose, eCamAll) == 1 && p.key[1].look_kind == eLookActor && p.key[1].look_weight == 1 && p.key[1].look_offset[1] == 1);
	look[1].look_kind = eLookNone;
	p = path_of(look, 2);
	CHECK(CamSetKey(p, kSecond, pose, eCamAll) == 1 && p.key[1].look_kind == eLookNone);

	// Refused: no channel, a bad pose, no room.
	CHECK(CamSetKey(p, kSecond, pose, 0) == -1);
	const uint32_t nan_bits = 0x7FC00000;
	memcpy(&pose.pos[1], &nan_bits, 4);
	CHECK(CamSetKey(p, kSecond, pose, eCamAll) == -1 && p.key[1].pos[1] == 0);
	pose.pos[1] = 0;
	SCamPath full = CamDefaultPath();
	for (int i = 0; i < kCamMaxKeys; ++i) full.key.push_back(key((float)i, 0, 0, 0));
	CHECK(CamSetKey(full, 500000, pose, eCamAll) == -1 && CamSetKey(full, kSecond, pose, eCamAll) == 1);
	CCamPath c;
	CHECK(c.Build(full));
	full.key.push_back(key((float)kCamMaxKeys, 0, 0, 0));
	CHECK(!c.Build(full));
}

static void test_timing_tools()
{
	SCamPath p = random_path(8, false);
	p.key[3].mask = eCamDir;                                          // no position
	CHECK(CamEvenSpeed(p, 0, 7));
	CCamPath c;
	CHECK(c.Build(p));
	const float even = c.Length() / cam_detail::Seconds(p.key[7].t_us);
	for (int i = 0; i <= 100; ++i) CHECK(fabsf(c.DistanceAt(p.key[7].t_us * i / 100) - even * cam_detail::Seconds(p.key[7].t_us * i / 100)) < 0.002f);
	CHECK(p.key[3].t_us > p.key[2].t_us && p.key[3].t_us < p.key[4].t_us);

	// A part of the path, with a hold that keeps its second.
	const SCamKey k[6] = { key(0, 0, 0, 0), key(1, 1, 0, 0), key(2, 11, 0, 0), key(3, 11, 0, 0), key(9, 41, 0, 0), key(10, 100, 0, 0) };
	p = path_of(k, 6, eCurveLinear);
	CHECK(CamEvenSpeed(p, 1, 4));
	CHECK(p.key[0].t_us == 0 && p.key[1].t_us == kSecond && p.key[4].t_us == 9 * kSecond && p.key[5].t_us == 10 * kSecond);
	CHECK(llabs(p.key[2].t_us - 2750000) < 5 && llabs(p.key[3].t_us - p.key[2].t_us - kSecond) < 5);
	CHECK(!CamEvenSpeed(p, 1, 2) && !CamEvenSpeed(p, -1, 3) && !CamEvenSpeed(p, 0, 6));
	const SCamKey spot[3] = { key(0, 0, 0, 0), key(1, 0, 0, 0), key(2, 0, 0, 0) };
	SCamPath s = path_of(spot, 3);
	CHECK(!CamEvenSpeed(s, 0, 2));
	// Very short pieces stay in order.
	const SCamKey tiny[4] = { key(0, 0, 0, 0), key(0.4f, 0.002f, 0, 0), key(0.8f, 0.004f, 0, 0), key(1, 5000, 0, 0) };
	s = path_of(tiny, 4);
	CHECK(CamEvenSpeed(s, 0, 3) && CamPathValid(s) && s.key[2].t_us == 2000 && s.key[3].t_us == kSecond);

	p = path_of(k, 6);
	CHECK(CamScaleDuration(p, 20 * kSecond) && p.key[1].t_us == 2 * kSecond && p.key[5].t_us == 20 * kSecond);
	CHECK(CamScaleDuration(p, 5000) && CamPathValid(p) && p.key[5].t_us == 5000 && !CamScaleDuration(p, 4999));
	for (int i = 0; i < 6; ++i) CHECK(p.key[i].t_us == i * kCamKeyGap);
	CHECK(CamScaleDuration(p, kCamMaxTime) && CamPathValid(p) && !CamScaleDuration(p, kCamMaxTime + 1));

	p = path_of(k, 6);
	CHECK(CamShiftKeys(p, 2, 3, 500000) == 500000 && p.key[2].t_us == 2500000 && p.key[3].t_us == 3500000);
	CHECK(CamShiftKeys(p, 2, 3, 60 * kSecond) == 5500000 - kCamKeyGap && p.key[3].t_us == 9 * kSecond - kCamKeyGap);
	CHECK(CamShiftKeys(p, 2, 3, -60 * kSecond) < 0 && p.key[2].t_us == kSecond + kCamKeyGap);
	CHECK(CamShiftKeys(p, 0, 5, -3 * kSecond) == -3 * kSecond && CamRebase(p) == -3 * kSecond && CamPathValid(p));
	CHECK(CamShiftKeys(p, 3, 6, 5) == 0 && CamShiftKeys(p, 3, 2, 5) == 0);

	// Backwards: the same places at mirrored times, and twice is the path itself.
	p = random_path(7, false);
	SCamPath r = p;
	CamReverse(r);
	CCamPath a, b;
	CHECK(a.Build(p) && b.Build(r));
	for (int i = 0; i <= 200; ++i)
	{
		const int64_t t = p.key[6].t_us * i / 200;
		SCamPose x, y;
		a.Eval(t, 0, x); b.Eval(p.key[6].t_us - t, 0, y);
		CHECK(gap(x.pos, y.pos) < 2e-3f && fabsf(x.yaw_deg - y.yaw_deg) < 1e-3f);
	}
	CamReverse(r);
	for (int i = 0; i < 7; ++i) CHECK(r.key[i].t_us == p.key[i].t_us && r.key[i].yaw == p.key[i].yaw);
}

static void test_moving()
{
	// "Relative to the actor": what the camera sees of the actor is the same at the new anchor.
	SCamPath p = random_path(6, false);
	const float origin[3] = { p.key[0].pos[0], p.key[0].pos[1], p.key[0].pos[2] };
	for (int i = 0; i < 6; ++i) for (int a = 0; a < 3; ++a) p.key[i].pos[a] -= origin[a];
	p.anchor.pos[0] = 5; p.anchor.pos[1] = 1; p.anchor.pos[2] = -3; p.anchor.yaw = 30;
	aim(p.key[2], eLookPoint);
	p.key[2].look_point[0] = 4; p.key[2].look_point[2] = 9; p.key[2].look_offset[0] = 1;
	SCamPath q = p;
	const SCamAnchor to = { { -200, 8, 120 }, 170 };
	CamMoveToAnchor(q, to);
	CHECK(q.anchor.yaw == 170 && q.anchor.pos[0] == -200);
	CCamPath a, b;
	CHECK(a.Build(p) && b.Build(q));
	const float turn = 140 * cam_detail::kRadPerDeg, c = cosf(turn), s = sinf(turn);
	for (int i = 0; i <= 300; ++i)
	{
		const int64_t t = p.key[5].t_us * i / 300;
		SCamPose x, y;
		a.Eval(t, 0, x); b.Eval(t, 0, y);
		const float d[3] = { x.pos[0] - 5, x.pos[1] - 1, x.pos[2] + 3 };
		const float place[3] = { -200 + d[0] * c + d[2] * s, 8 + d[1], 120 + d[2] * c - d[0] * s };
		const float dir[3] = { x.dir[0] * c + x.dir[2] * s, x.dir[1], x.dir[2] * c - x.dir[0] * s };
		CHECK(gap(place, y.pos) < 2e-3f && gap(dir, y.dir) < 2e-4f && fabsf(y.top[1] - x.top[1]) < 2e-4f);
	}
	CamMoveToAnchor(q, p.anchor);
	for (int i = 0; i < 6; ++i) CHECK(gap(q.key[i].pos, p.key[i].pos) < 1e-3f && fabsf(q.key[i].yaw - p.key[i].yaw) < 1e-3f);
	// A quarter turn to the right about a point: forward becomes right.
	const SCamKey k = key(0, 1, 2, 4, 0);
	SCamPath one = path_of(&k, 1);
	const float center[3] = { 1, 0, 1 };
	CamRotate(one, center, 90);
	CHECK(fabsf(one.key[0].pos[0] - 4) < 1e-5f && one.key[0].pos[1] == 2 && fabsf(one.key[0].pos[2] - 1) < 1e-5f && one.key[0].yaw == 90);
}

static bool same_path(const SCamPath& a, const SCamPath& b)
{
	if (strcmp(a.name, b.name) || strcmp(a.level, b.level) || memcmp(&a.anchor, &b.anchor, sizeof(a.anchor))) return false;
	if (a.curve != b.curve || a.ease_ends != b.ease_ends || a.key.size() != b.key.size()) return false;
	return a.key.empty() || !memcmp(&a.key[0], &b.key[0], a.key.size() * sizeof(SCamKey));
}

static SCamPath file_path()
{
	SCamPath p = random_path(5, false);
	strcpy_s(p.name, "bridge-pass_1"); strcpy_s(p.level, "l01_escape");
	p.anchor.pos[0] = 0.1f; p.anchor.yaw = -1e-30f;
	p.ease_ends = true;
	p.key[1].mask = eCamPos | eCamFov;
	aim(p.key[2], eLookPuppet, 0.3f);
	strcpy_s(p.key[2].look_name, "actors\\hero\\stalker_1.ogf:stalker"); p.key[2].look_ordinal = 12; p.key[2].look_offset[1] = 1.7f;
	aim(p.key[3], eLookActor);
	aim(p.key[4], eLookPoint);
	p.key[4].look_point[2] = 1.f / 3;
	return p;
}

static bool parse(const std::string& s, SCamPath& out, SCamFileError& e) { return CamParsePath(s.c_str(), s.size(), out, e); }

static void test_file_round_trip()
{
	SCamPath p = file_path(), q;
	SCamFileError e;
	std::string text, again;
	CHECK(CamWritePath(p, text) && parse(text, q, e) && same_path(p, q) && CamWritePath(q, again) && again == text);
	printf("%s", text.c_str());
	for (int round = 0; round < 300; ++round)                         // any bits that are a valid value
	{
		SCamPath r = random_path(20, false);
		for (size_t i = 0; i < r.key.size(); ++i) for (int a = 0; a < 3; ++a)
		{
			const uint32_t bits = rnd();
			float v;
			memcpy(&v, &bits, 4);
			if (cam_detail::Within(v, -1e5f, 1e5f)) r.key[i].pos[a] = v;
		}
		CHECK(CamWritePath(r, text) && parse(text, q, e) && same_path(r, q));
	}
	const SCamPath none = CamDefaultPath();
	CHECK(CamWritePath(none, text) && parse(text, q, e) && same_path(none, q));
	// Windows line ends, comments, empty lines, spaces.
	CHECK(parse("# made by hand\r\nsrcam 1\r\n\r\ncurve linear\r\nanchor 1,2,3  4\r\nease_ends 0\r\nkey  mask=F   t=0 fov=20 \r\nend", q, e));
	CHECK(q.curve == eCurveLinear && q.key.size() == 1 && q.key[0].fov == 20 && q.key[0].mask == eCamFov && q.anchor.yaw == 4);
	// The locale of the program does not matter.
	CHECK(setlocale(LC_ALL, "German_Germany.1252") != 0);
	CHECK(CamWritePath(p, text) && parse(text, q, e) && same_path(p, q) && text == again);
	setlocale(LC_ALL, "C");
	// Not written: a bad path.
	p.key[0].t_us = 1;
	CHECK(!CamWritePath(p, text));
	p = file_path(); strcpy_s(p.name, "..\\x");
	CHECK(!CamWritePath(p, text));
	CHECK(CamNameValid("a-b_9") && !CamNameValid("") && !CamNameValid("A") && !CamNameValid("a b") && !CamNameValid("a.b"));
	CHECK(!CamNameValid(std::string(64, 'a').c_str()) && CamNameValid(std::string(63, 'a').c_str()));
}

static void test_file_hostile()
{
	const std::string head = "srcam 1\nanchor 0,0,0 0\ncurve smooth\nease_ends 0\n", tail = "end\n", k0 = "key t=0 mask=P pos=0,0,0\n";
	const char* const bad_lines[] = {
		"key t=0 mask=P pos=nan,0,0\n", "key t=0 mask=P pos=inf,0,0\n", "key t=0 mask=P pos=1e39,0,0\n", "key t=0 mask=P pos=2e5,0,0\n", "key t=0 mask=P pos=0,0\n",
		"key t=0 mask=P pos=0,0,0,\n", "key t=0 mask=P pos=0,0,0,0\n", "key t=0 mask=P pos=0,,0\n", "key t=0 mask=P pos=\n", "key t=0 mask=P pos=0,0,0x\n", "key t=0 mask=P\n",
		"key mask=P pos=0,0,0\n", "key t=0 pos=0,0,0\n", "key t=0 mask= pos=0,0,0\n", "key t=0 mask=PP pos=0,0,0\n", "key t=0 mask=X pos=0,0,0\n", "key t=1 mask=P pos=0,0,0\n",
		"key t=0 mask=F fov=0\n", "key t=0 mask=F fov=171\n", "key t=0 mask=F fov=90 fov=90\n", "key t=0 mask=F fov=90 boom=1\n", "key t=0 mask=D dir=1\n", "key t=0.5 mask=F fov=90\n",
		"key t=99999999999999999999999 mask=F fov=90\n", "key t=0 mask=D dir=0,0 look=puppet weight=1\n", "key t=0 mask=D dir=0,0 look=me weight=1\n", "key t=0 mask=D dir=0,0 look=actor weight=2\n",
		"key t=0 mask=D dir=0,0 look=actor weight=1 name=a%b\n", "key t=0 mask=D dir=0,0 look=puppet name=a ordinal=-1 weight=1\n", "key t=0 mask=P pos=0,0,0\nkey t=0 mask=P pos=0,0,0\n",
		"key t=0 mask=P pos=0,0,0\nkey t=864000000001 mask=P pos=0,0,0\n", "key\n", "keys 3\n", "srcam 1\n", "curve smooth\n", "name A\n", "name ../x\n", "level a b\n", "name\n" };
	SCamPath q = CamDefaultPath();
	SCamFileError e;
	CHECK(parse(head + k0 + tail, q, e));
	for (size_t i = 0; i < sizeof(bad_lines) / sizeof(bad_lines[0]); ++i)
	{
		const bool refused = !parse(head + bad_lines[i] + tail, q, e);
		if (!refused) printf("  accepted: %s", bad_lines[i]);
		CHECK(refused && e.line >= 5 && e.text[0] && q.key.size() == 1);   // and the caller's path is as it was
	}
	const char* const bad_files[] = { "", "srcam 2\nend\n", "srcam 1\nend\n", "srproj 1\n", "end\n", "srcam\n", "srcam 1 1\n", "\n\n\n" };
	for (size_t i = 0; i < sizeof(bad_files) / sizeof(bad_files[0]); ++i) CHECK(!parse(bad_files[i], q, e));
	CHECK(!parse(head + k0, q, e) && !strcmp(e.text, "the file is cut off"));
	CHECK(!parse(head + tail + k0, q, e));
	CHECK(!parse(head + tail + "x\n", q, e) && !parse(head + std::string("key t=0\0", 8) + tail, q, e) && !CamParsePath(0, 0, q, e));
	std::string many = head;
	for (int i = 0; i <= kCamMaxKeys; ++i) many += "key t=" + std::to_string(i) + " mask=F fov=90\n";
	CHECK(!parse(many + tail, q, e) && !strcmp(e.text, "too many keys"));
	CHECK(!parse(std::string(kCamMaxFile + 1, ' '), q, e));
	// The largest file that the writer makes can be read.
	SCamPath large = CamDefaultPath();
	SCamKey fat = key(0, -12345.678f, -1.2345678e-20f, -54321.12f, -1.2345678e-20f, -1.2345678e-20f, -1.2345678e-20f, 89.123456f);
	aim(fat, eLookPoint, 0.12345678f);
	memset(fat.look_name, 'x', kCamLookNameSize - 1);
	for (int a = 0; a < 3; ++a) fat.look_point[a] = fat.look_offset[a] = -1.2345678e-20f;
	for (int i = 0; i < kCamMaxKeys; ++i) { fat.t_us = i ? kCamMaxTime - kCamMaxKeys + 1 + i : 0; large.key.push_back(fat); }
	std::string text;
	CHECK(CamWritePath(large, text) && text.size() < kCamMaxFile && parse(text, q, e) && same_path(large, q));

	// Damaged copies: refused or valid, never a crash.
	CHECK(CamWritePath(file_path(), text));
	int taken = 0;
	for (int round = 0; round < 60000; ++round)
	{
		std::string s = text;
		for (int n = 1 + rnd() % 4; n > 0; --n)
		{
			const size_t at = rnd() % s.size();
			switch (rnd() % 4)
			{
			case 0: s[at] = (char)rnd(); break;
			case 1: s.erase(at, 1 + rnd() % 20); break;
			case 2: s.insert(at, s.substr(rnd() % s.size(), rnd() % 60)); break;
			case 3: s[at] = "0123456789.,-+eE= \n"[rnd() % 19]; break;
			}
			if (s.empty()) s = "x";
		}
		if (!parse(s, q, e)) continue;
		++taken;
		CCamPath c;
		SCamPose o;
		CHECK(CamPathValid(q) && c.Build(q));
		const int64_t end = q.key.empty() ? 0 : q.key.back().t_us;
		for (int i = 0; i <= 4; ++i) { c.Eval(end / 4 * i, 0, o); CHECK(cam_detail::Within3(o.pos, 1e6f) && cam_detail::Within3(o.top, 1.001f)); }
	}
	printf("  %d of 60000 damaged files were still valid\n", taken);
}

static int nanoseconds(std::chrono::steady_clock::duration d, int count) { return (int)(std::chrono::duration_cast<std::chrono::nanoseconds>(d).count() / count); }

static void perf()
{
	SCamPath p = random_path(30, false);
	STargets targets;
	CCamPath c;
	const int64_t end = p.key.back().t_us;
	for (int pass = 0; pass < 3; ++pass)
	{
		if (pass == 2) for (int i = 0; i < 30; ++i) aim(p.key[i], eLookActor);
		c.Build(p);
		float sum = 0;
		const auto a = std::chrono::steady_clock::now();
		for (int i = 0; i < 100000; ++i)
		{
			SCamPose o;
			if (pass) c.Eval(end * i / 100000, &targets, o); else c.Position(end * i / 100000, o.pos);
			sum += o.pos[0];
		}
		const auto b = std::chrono::steady_clock::now();
		static const char* const what[] = { "Position", "Eval", "Eval with look-at" };
		printf("  %s: %d ns (%d)\n", what[pass], nanoseconds(b - a, 100000), sum > 0);
	}
	// Straight above the actor all the time: the dearest case.
	SCamKey k = key(0, 0, 5, 0);
	aim(k, eLookActor);
	c.Build(path_of(&k, 1));
	SCamPose o;
	const auto a = std::chrono::steady_clock::now();
	for (int i = 0; i < 1000; ++i) c.Eval(i * 777, &targets, o);
	const auto b = std::chrono::steady_clock::now();
	for (int i = 0; i < 100; ++i) c.Build(p);
	const auto d = std::chrono::steady_clock::now();
	printf("  Eval straight above the target: %d ns, Build of 30 keys: %d us\n", nanoseconds(b - a, 1000), nanoseconds(d - b, 100) / 1000);
}

static void run(const char* name, void (*test)())
{
	const int before = g_fail;
	test();
	printf("%s: %s\n", g_fail == before ? "ok" : "FAIL", name);
}

int main()
{
	// The debug runtime fills the rest of a strcpy_s buffer with a pattern; same_path compares whole keys.
	_CrtSetDebugFillThreshold(0);
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	run("key_counts", test_key_counts);
	run("curve_shape", test_curve_shape);
	run("keys_are_met", test_keys_are_met);
	run("speed_is_continuous", test_speed_is_continuous);
	run("turn_rate_uneven_keys", test_turn_rate_uneven_keys);
	run("coincident_keys", test_coincident_keys);
	run("missing_channels", test_missing_channels);
	run("roll_and_basis", test_roll_and_basis);
	run("blend_nearly_opposite", test_blend_nearly_opposite);
	run("look_at", test_look_at);
	run("vertical_look_at_pass", test_vertical_look_at_pass);
	run("steep_key_beside_look_at", test_steep_key_beside_look_at);
	run("set_key", test_set_key);
	run("timing_tools", test_timing_tools);
	run("moving", test_moving);
	run("file_round_trip", test_file_round_trip);
	run("file_hostile", test_file_hostile);
	run("perf", perf);
	if (g_fail) { printf("FAILED: %d checks\n", g_fail); return 1; }
	printf("all ok\n");
	return 0;
}
