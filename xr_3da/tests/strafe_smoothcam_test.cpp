// Standalone unit test for StrafeSmoothCam.h (not part of any vcxproj).
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "StrafeSmoothCam.h"

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

static bool near(float a, float b, float eps)
{
	const float d = a - b;
	return d <= eps && -d <= eps;
}

static float absf(float a)
{
	return a < 0.f ? -a : a;
}

static const float kDeg = 3.1415926535897932384626433832795f / 180.f;
static const float kDt = 0.01f;		// one 10 ms update
static const float kSpeed = 6.f;	// a flight speed in m/s
static const float kW = strafe_smoothcam::kSettle / strafe_smoothcam::kFollowSeconds;

// A horizontal velocity of the given speed along the camera-yaw heading a: (sin a, cos a) * speed.
struct Vel
{
	float x, z;
};

static Vel Along(float a, float speed = kSpeed)
{
	Vel v = { sinf(a) * speed, cosf(a) * speed };
	return v;
}

static const Vel kStill = { 0.f, 0.f };

// One bot write of 10 ms (airborne, in the jump) that found the camera yaw before and the velocity v.
static void Write(strafe_smoothcam::State& st, float before, Vel v, float hold = 0.5f, float dt = kDt)
{
	strafe_smoothcam::OnBotTick(st, true, true, before, v.x, v.z, hold, dt, true, true);
}

// One idle update (no bot write) of 10 ms with the given fade time, velocity and physics state.
static void Idle(strafe_smoothcam::State& st, float hold, bool airborne, bool jumping, Vel v = kStill, float dt = kDt)
{
	strafe_smoothcam::OnBotTick(st, true, false, 0.f, v.x, v.z, hold, dt, airborne, jumping);
}

// Engages the view at h0 with a flight heading target; dt 0, so that nothing has moved yet.
static void Engage(strafe_smoothcam::State& st, float h0, float target, float hold = 0.5f)
{
	strafe_smoothcam::Reset(st);
	Write(st, h0, Along(target), hold, 0.f);
}

int main()
{
	using namespace strafe_smoothcam;
	State st;

	// Wrap.
	check(Wrap(0.f) == 0.f, "Wrap(0) == 0");
	check(Wrap(kPi) == kPi, "Wrap(pi) == pi (the upper end is kept)");
	check(near(Wrap(-kPi), kPi, 1e-6f), "Wrap(-pi) == pi (the lower end is open)");
	check(near(Wrap(kPi + 0.1f), -kPi + 0.1f, 1e-5f), "Wrap(pi + 0.1) == -pi + 0.1");
	check(near(Wrap(-kPi - 0.1f), kPi - 0.1f, 1e-5f), "Wrap(-pi - 0.1) == pi - 0.1");
	check(near(Wrap(-kTwoPi + 0.05f), 0.05f, 1e-5f), "Wrap(-2pi + 0.05) == 0.05 (the raw (-2pi, 0] range)");
	check(near(Wrap(3.f * kTwoPi + 0.2f), 0.2f, 1e-4f), "Wrap(6pi + 0.2) == 0.2");
	check(Wrap(1e30f) == 0.f && Wrap(-1e30f) == 0.f, "a huge angle wraps to 0 without looping");
	volatile float zero = 0.f;	// 0/0 makes a NaN
	check(Wrap(zero / zero) == 0.f, "NaN wraps to 0");

	// The flight heading uses the camera-yaw convention yaw = atan2(dir.x, dir.z).
	{
		float a = 9.f;
		check(FlightHeading(1.f, 0.f, a) && near(a, kPi / 2.f, 1e-6f), "velocity +x is heading +pi/2");
		check(FlightHeading(0.f, -2.f, a) && near(absf(a), kPi, 1e-6f), "velocity -z is heading pi");
		a = 9.f;
		check(!FlightHeading(0.3f, 0.3f, a) && a == 9.f, "below 0.5 m/s no heading is taken");
		check(FlightHeading(0.f, 0.5f, a) && a == 0.f, "0.5 m/s exactly is taken");
		check(!FlightHeading(zero / zero, 1.f, a), "a NaN velocity gives no heading");
	}

	// Engage: the first write starts the view at the camera yaw the bot found, with no rate: no jump.
	Reset(st);
	Write(st, -1.0f, Along(0.5f), 0.5f, 0.f);
	check(st.active && st.h == -1.0f && st.rate == 0.f && near(st.target, 0.5f, 1e-6f),
		"the first write engages the view at the yaw before the write (dt 0: h == yaw_before), target the flight heading");
	OnCameraUpdate(st, true, 0.f, true, -1.0f - 30.f * kDeg);	// the bot wrote a turn of -30 deg
	check(near(Wrap(-1.0f - 30.f * kDeg + RenderOffset(st)), -1.0f, 1e-6f),
		"the render of the engage update draws the yaw before the write, not the bot's turn");
	Reset(st);
	Write(st, -kTwoPi + 0.1f, Along(0.1f), 0.5f, 0.f);
	check(near(st.h, 0.1f, 1e-5f), "a raw yaw in (-2pi, 0] engages at its wrapped value");
	// With a time step the engage update advances the filter by its first step only: (1 - (1 + w dt) e^-w dt) of the
	// error, from rest.
	Reset(st);
	Write(st, 0.f, Along(1.0f));
	{
		const float g = 1.f - (1.f + kW * kDt) * expf(-kW * kDt);
		check(near(st.h, g * 1.0f, 1e-5f), "the engage update moves h by the filter's first step from rest only");
	}
	// Below the minimum speed at the engage the target is h itself: nothing turns.
	Reset(st);
	Write(st, -0.7f, Along(2.f, 0.2f));
	check(st.active && st.h == -0.7f && st.target == -0.7f && st.rate == 0.f,
		"engaged below 0.5 m/s the target is the engage yaw and the view stands still");
	// Later writes do not move h: the bot's yaw is never used.
	Engage(st, 0.f, 0.f);
	for (int i = 0; i < 20; ++i) Write(st, -1.f - 0.1f * i, Along(0.f));
	check(st.h == 0.f && st.rate == 0.f, "the bot's writes (whatever yaw) do not turn the view while the heading stands");

	// A constant target is reached within 1 percent in 100 ms (10 updates, the engage update included), with no
	// overshoot.
	{
		Reset(st);
		Write(st, 0.f, Along(1.0f));
		bool monotone = true;
		float prev = st.h;
		for (int i = 1; i < 10; ++i)
		{
			Write(st, 0.f, Along(1.0f));
			if (st.h < prev || st.h > 1.0f) monotone = false;
			prev = st.h;
		}
		const float err100 = absf(st.h - 1.0f);
		for (int i = 0; i < 200; ++i)
		{
			Write(st, 0.f, Along(1.0f));
			if (st.h < prev || st.h > 1.0f) monotone = false;
			prev = st.h;
		}
		char what[160];
		sprintf(what, "a step of 1 rad is 99 percent reached after 100 ms (error %.5f, at most 0.01)", err100);
		check(err100 <= 0.01f * 1.001f, what);
		check(monotone && near(st.h, 1.0f, 1e-5f), "the step is reached from below, no overshoot, and settles");
	}

	// A slowly turning target (1 rad/s, 0.01 rad per update) is followed with the lag of a critically damped filter:
	// 2 r / w at most (the target held over each update lags by less, never by more).
	{
		const float r = 1.f;
		float a = 0.f;
		Engage(st, 0.f, 0.f);
		float worst = 0.f, last = 0.f;
		for (int i = 0; i < 300; ++i)
		{
			a = Wrap(a + r * kDt);
			Write(st, 0.f, Along(a));
			const float lag = Wrap(a - st.h);
			if (i >= 30 && absf(lag) > worst) worst = absf(lag);
			last = lag;
		}
		char what[200];
		sprintf(what, "a target turning at 1 rad/s is followed with a lag of %.5f rad (at most 2 r / w = %.5f, more than "
			"2 r / w - r dt = %.5f), behind the target", worst, 2.f * r / kW, 2.f * r / kW - r * kDt);
		check(worst <= 2.f * r / kW * 1.001f && last > 2.f * r / kW - r * kDt, what);
	}

	// Below the minimum speed the target keeps its previous value.
	Engage(st, 0.f, 1.0f);
	for (int i = 0; i < 5; ++i) Write(st, 0.f, Along(1.0f));
	for (int i = 0; i < 100; ++i) Write(st, 0.f, Along(-2.0f, 0.45f));
	check(near(st.target, 1.0f, 1e-6f) && near(st.h, 1.0f, 1e-4f),
		"a velocity below 0.5 m/s keeps the target (the view settles on the last flight heading)");
	for (int i = 0; i < 100; ++i) Idle(st, 10.f, false, false, kStill);
	check(near(st.target, 1.0f, 1e-6f) && st.active, "no actor or a standing actor (velocity 0) keeps the target too");

	// The short way across +-pi: no spin. A target 170 deg to either side is turned to directly, never more than 180
	// deg, and a target across the seam is turned to through pi.
	{
		const float steps[] = { 170.f * kDeg, -170.f * kDeg };
		for (int c = 0; c < 2; ++c)
		{
			Engage(st, 0.f, steps[c]);
			float path = 0.f, prev = st.h, most = 0.f;
			for (int i = 0; i < 300; ++i)
			{
				Write(st, 0.f, Along(steps[c]));
				path += Wrap(st.h - prev);
				prev = st.h;
				if (absf(path) > most) most = absf(path);
			}
			char what[160];
			sprintf(what, "a target step of %+.0f deg turns the short way (path %+.2f deg, at most %.2f deg away)",
				steps[c] / kDeg, path / kDeg, most / kDeg);
			check(near(path, steps[c], 1e-3f) && most <= absf(steps[c]) + 1e-3f, what);
		}
		Engage(st, 170.f * kDeg, -170.f * kDeg);
		float path = 0.f, prev = st.h;
		for (int i = 0; i < 300; ++i)
		{
			Write(st, 0.f, Along(-170.f * kDeg));
			path += Wrap(st.h - prev);
			prev = st.h;
		}
		char what[160];
		sprintf(what, "from +170 deg to -170 deg the view turns +20 deg through pi (path %+.2f deg)", path / kDeg);
		check(near(path, 20.f * kDeg, 1e-3f), what);
	}

	// dt 0 (paused, held) changes nothing: neither the view nor the hold moves.
	Engage(st, 0.f, 1.0f, 0.3f);
	for (int i = 0; i < 3; ++i) Write(st, 0.f, Along(1.0f), 0.3f);
	Idle(st, 0.3f, true, false, Along(1.0f));		// the landing update
	Idle(st, 0.3f, false, false, Along(1.0f));		// time 0
	for (int i = 0; i < 5; ++i) Idle(st, 0.3f, false, false, Along(1.0f));
	{
		const State before = st;
		for (int i = 0; i < 1000; ++i) Idle(st, 0.3f, false, false, Along(1.0f), 0.f);
		check(st.active && st.h == before.h && st.rate == before.rate && st.held == before.held,
			"1000 updates with dt 0 move neither the view nor the hold");
	}

	// Disabled resets.
	Engage(st, 0.f, 1.0f);
	Write(st, 0.f, Along(1.0f));
	OnCameraUpdate(st, true, 0.f, true, 0.f);
	strafe_smoothcam::OnBotTick(st, false, true, 0.f, 1.f, 1.f, 0.5f, kDt, true, true);
	check(!st.active && st.h == 0.f && st.offset == 0.f && st.view_offset == 0.f && !st.steering,
		"OnBotTick disabled resets");
	Engage(st, 0.f, 1.0f);
	Write(st, 0.f, Along(1.0f));
	OnCameraUpdate(st, true, 0.f, true, 0.f);
	OnCameraUpdate(st, false, 0.f, true, 0.f);
	check(!st.active && st.offset == 0.f && st.view_offset == 0.f && !st.steering, "OnCameraUpdate disabled resets");

	// An idle update without a steered jump before it does nothing.
	Reset(st);
	Idle(st, 0.5f, false, false, Along(1.0f));
	check(!st.active && st.h == 0.f && !st.steering, "idle without steering stays disengaged");

	// The render offset makes the drawn yaw h for any camera yaw (the mouse, recoil or the bot turned it), and is 0
	// while disengaged.
	{
		Engage(st, 0.3f, 0.3f);
		const float cams[] = { 0.3f, -1.0f, -3.1f, 3.1f, -kTwoPi + 0.2f, -5.5f, 2.0f };
		bool ok = true;
		for (int i = 0; i < 7; ++i)
		{
			OnCameraUpdate(st, true, 0.f, true, cams[i]);
			if (!near(Wrap(cams[i] + RenderOffset(st) - st.h), 0.f, 1e-5f)) ok = false;
		}
		check(ok, "inert 0: camera yaw + render offset == h for any camera yaw");
		OnCameraUpdate(st, true, 0.f, false, 2.0f);
		check(RenderOffset(st) == 0.f, "no actor at the camera update: render offset 0");
		Reset(st);
		OnCameraUpdate(st, true, 0.f, true, 2.0f);
		check(RenderOffset(st) == 0.f, "disengaged: render offset 0");
	}

	// The fade time (tas_strafebot_smoothcam_fadetime): 0 switches on the first idle update, whatever the delta, in
	// the air too.
	Engage(st, 0.f, 1.0f, 0.f);
	Write(st, 0.f, Along(1.0f), 0.f);
	Idle(st, 0.f, false, false);
	check(!st.active && st.h == 0.f && st.held == 0.f, "fade time 0: the first idle update switches to the real camera");
	Engage(st, 0.f, 1.0f, 0.f);
	Idle(st, 0.f, false, false, kStill, 0.f);
	check(!st.active, "fade time 0: the first idle update switches with a delta of 0 too");
	Engage(st, 0.f, 1.0f, 0.f);
	Idle(st, 0.f, true, true);
	check(!st.active, "fade time 0: the first idle update switches in the air too");
	// With inert 0 the render offset follows the switch in the same camera update.
	Engage(st, 0.f, 1.0f, 0.f);
	Write(st, 0.f, Along(1.0f), 0.f);
	OnCameraUpdate(st, true, 0.f, true, -0.4f);
	check(RenderOffset(st) != 0.f, "inert 0: the render offset is set while engaged");
	Idle(st, 0.f, true, false);
	OnCameraUpdate(st, true, 0.f, true, -0.4f);
	check(RenderOffset(st) == 0.f, "inert 0: the render offset is 0 in the same update as the switch");

	// 300 ms at 10 ms updates, every idle update on the ground: the first one is the hold's time 0, so the view stays
	// for 30 idle updates and switches on the 31st, 300 ms after time 0.
	Engage(st, 0.f, 1.0f, 0.3f);
	{
		bool held_ok = true;
		for (int i = 1; i <= 30; ++i)
		{
			Idle(st, 0.3f, false, false);
			if (!st.active || st.steering) held_ok = false;
		}
		check(held_ok, "fade time 0.3: the view stays for 30 idle updates of 10 ms (the first one on the ground is time 0)");
		Idle(st, 0.3f, false, false);
		check(!st.active && st.held == 0.f, "fade time 0.3: the 31st idle update, 300 ms after time 0, switches");
		Idle(st, 0.3f, false, false);
		check(!st.active, "fade time 0.3: later idle updates stay disengaged");
	}
	// Paused updates (delta 0) do not advance the hold.
	Engage(st, 0.f, 1.0f, 0.3f);
	for (int i = 0; i < 10; ++i) Idle(st, 0.3f, false, false);
	for (int i = 0; i < 1000; ++i) Idle(st, 0.3f, false, false, kStill, 0.f);
	check(st.active && near(st.held, 0.09f, 1e-5f), "delta 0 updates do not advance the hold");
	for (int i = 0; i < 20; ++i) Idle(st, 0.3f, false, false);
	check(st.active, "the hold resumes after the pause (30 idle updates of 10 ms still engaged)");
	Idle(st, 0.3f, false, false);
	check(!st.active, "and switches on its 31st ticked idle update");
	// A write during the hold clears it, the view goes on from where it is, and the next idle stretch starts a full
	// hold of its own.
	Engage(st, 0.f, 1.0f, 0.3f);
	for (int i = 0; i < 5; ++i) Write(st, 0.f, Along(1.0f), 0.3f);
	for (int i = 0; i < 20; ++i) Idle(st, 0.3f, false, false);
	{
		const float h_before = st.h;
		Write(st, -2.f, Along(1.0f), 0.3f, 0.f);
		check(st.active && st.steering && st.held == 0.f && st.h == h_before,
			"a write during the hold clears it and keeps the view where it is (no re-engage)");
		bool held_ok = true;
		for (int i = 1; i <= 30; ++i)
		{
			Idle(st, 0.3f, false, false);
			if (!st.active) held_ok = false;
		}
		check(held_ok, "the idle stretch after the second hop holds a full 30 updates");
		Idle(st, 0.3f, false, false);
		check(!st.active, "and switches on its 31st");
	}
	// Disabled forgets the hold.
	Engage(st, 0.f, 1.0f, 0.3f);
	for (int i = 0; i < 5; ++i) Idle(st, 0.3f, false, false);
	strafe_smoothcam::OnBotTick(st, false, false, 0.f, 0.f, 0.f, 0.3f, kDt, false, false);
	check(!st.active && st.held == 0.f && !st.steering, "disabled clears the hold");
	// A steered jump after the switch engages again from the real camera.
	Engage(st, 0.f, 1.0f, 0.f);
	Idle(st, 0.f, false, false);
	Write(st, -2.5f, Along(1.0f), 0.f, 0.f);
	check(st.active && st.h == -2.5f && st.rate == 0.f, "a steered jump after the switch engages again at the yaw it found");

	// The hold counts ground time only (play-test finding 2026-11-29). Airborne updates keep the view, however long,
	// and keep the counted time.
	Engage(st, 0.f, 1.0f, 0.3f);
	for (int i = 0; i < 11; ++i) Idle(st, 0.3f, false, false);									// held 0.1
	for (int i = 0; i < 1000; ++i) Idle(st, 0.3f, true, false);
	check(st.active && near(st.held, 0.1f, 1e-5f) && st.stale,
		"airborne updates keep the view and the counted time, however long");
	// The landing update as the game reports it: the physics jump state is already clear, but the actor is still
	// reported airborne for that one update. The hold waits there; its time 0 is the next update, the first on the
	// ground, so the switch comes 31 updates after the landing update (300 ms after time 0).
	Engage(st, 0.f, 1.0f, 0.3f);
	Idle(st, 0.3f, true, false);																	// the landing update
	check(st.active && st.held == 0.f && st.waiting && !st.steering,
		"the landing update, still reported airborne, starts the hold and waits for its time 0");
	Idle(st, 0.3f, false, false);																	// time 0
	check(st.held == 0.f && !st.waiting, "the first update on the ground is time 0 and adds no game time");
	int switch_at = -1;
	for (int i = 2; i <= 40 && switch_at < 0; ++i)
	{
		Idle(st, 0.3f, false, false);
		if (!st.active) switch_at = i;
	}
	check(switch_at == 31, "and the switch comes 31 updates after the landing update (300 ms after time 0)");
	// Ground steeper than about 45 degrees: the physics never clears the jump state, and it still counts as ground.
	Engage(st, 0.f, 1.0f, 0.3f);
	switch_at = -1;
	for (int i = 0; i <= 40 && switch_at < 0; ++i)
	{
		Idle(st, 0.3f, false, true);
		if (!st.active) switch_at = i;
	}
	check(switch_at == 30, "a leftover jump state that never clears on the ground counts as ground (switch after 300 ms)");
	// A new jump being started (the jump state set on the ground after the actor stood there outside a jump): the time
	// stands still and is kept.
	Engage(st, 0.f, 1.0f, 0.3f);
	for (int i = 0; i < 11; ++i) Idle(st, 0.3f, false, false);									// held 0.1
	for (int i = 0; i < 50; ++i) Idle(st, 0.3f, false, true);
	check(st.active && near(st.held, 0.1f, 1e-5f) && !st.stale,
		"a new jump started on the ground pauses the hold, the time is kept");
	switch_at = -1;
	for (int i = 1; i <= 40 && switch_at < 0; ++i)
	{
		Idle(st, 0.3f, false, false);
		if (!st.active) switch_at = i;
	}
	check(switch_at == 20, "and it runs on from there (switch after the remaining 200 ms)");
	// Airborne flickers during the hold (stairs, bumpy ground) pause it without a restart.
	Engage(st, 0.f, 1.0f, 0.3f);
	Idle(st, 0.3f, true, false);																	// the landing update
	switch_at = -1;
	for (int i = 1; i <= 50 && switch_at < 0; ++i)												// i == 1 is time 0
	{
		const bool flicker = (i >= 5 && i <= 6) || (i >= 12 && i <= 14) || i == 20;				// 6 airborne updates
		Idle(st, 0.3f, flicker, false);
		if (!st.active) switch_at = i;
	}
	check(switch_at == 37, "airborne flickers only pause the hold (switch 31 + 6 updates after the landing)");
	// The bunny-hop chain as the game reports it (play-test log, the fastest re-jump): steer, the landing update
	// (airborne, the jump state already clear), 29 ground updates, the press of the next jump on the 30th update
	// after the landing (on the ground, not jumping), 1 update in the jump state and not airborne before takeoff,
	// then the bot's first write of the next hop. Time 0 is the first ground update, so the press update is at
	// 0.29 s and the update after it is a new jump being started (paused).
	{
		const float chain_holds[] = { 0.3f, 0.29f, 0.28f, 0.2f };
		const int chain_expect[] = { -1, 30, 29, 21 };
		for (int c = 0; c < 4; ++c)
		{
			const float h = chain_holds[c];
			Engage(st, 0.f, 1.0f, h);
			Write(st, 0.f, Along(1.0f), h);
			Idle(st, h, true, false, Along(1.0f));													// the landing update
			int chain_switch = -1;
			for (int i = 1; i <= 31; ++i)
			{
				Idle(st, h, false, i == 31, Along(1.0f, 0.2f));										// 29 on the ground, the press, 1 jumping
				if (chain_switch < 0 && !st.active) chain_switch = i;
			}
			const float h_before = st.h;
			Write(st, -2.f, Along(1.1f), h, 0.f);
			const bool carried = st.active && st.h == h_before && h_before != -2.f;
			char what[160];
			if (chain_expect[c] < 0)
			{
				sprintf(what, "chain with fade time %.2f: no switch before the next hop, its first write keeps the view on", h);
				check(chain_switch < 0 && carried, what);
			}
			else
			{
				sprintf(what, "chain with fade time %.2f: the switch comes on the ground, %d updates after the landing",
					h, chain_expect[c]);
				check(chain_switch == chain_expect[c] && !carried, what);
			}
		}
	}
	// Steering that ends in the air (wall contact, key release): the view stays through the rest of the flight and
	// the landing update (the hold waits), time 0 is the first update on the ground, so the switch comes 30 updates
	// after it.
	Engage(st, 0.f, 1.0f, 0.3f);
	for (int i = 0; i < 40; ++i) Idle(st, 0.3f, true, true);
	Idle(st, 0.3f, true, false);																	// the landing update
	{
		const bool held_ok = st.active && st.held == 0.f && st.waiting;
		switch_at = -1;
		for (int i = 0; i <= 40 && switch_at < 0; ++i)											// i == 0 is time 0
		{
			Idle(st, 0.3f, false, false);
			if (!st.active) switch_at = i;
		}
		check(held_ok && switch_at == 30, "steering ended in the air stays through the flight and switches after 300 ms of "
			"ground time");
	}
	// After time 0 an unsteered hop during the hold pauses the time and it runs on after the landing.
	Engage(st, 0.f, 1.0f, 0.3f);
	for (int i = 0; i < 11; ++i) Idle(st, 0.3f, false, false);									// held 0.1
	Idle(st, 0.3f, false, true);																	// a new jump started
	for (int i = 0; i < 60; ++i) Idle(st, 0.3f, true, true);										// its flight
	Idle(st, 0.3f, true, false);																	// its landing update
	check(near(st.held, 0.1f, 1e-5f) && !st.waiting, "an unsteered hop during the hold keeps the counted time");
	switch_at = -1;
	for (int i = 1; i <= 40 && switch_at < 0; ++i)
	{
		Idle(st, 0.3f, false, false);
		if (!st.active) switch_at = i;
	}
	check(switch_at == 20, "and the time runs on after it (switch after the remaining 200 ms)");
	// During the hold the view keeps following the flight heading.
	Engage(st, 0.f, 0.f, 0.5f);
	for (int i = 0; i < 30; ++i) Idle(st, 0.5f, true, true, Along(0.8f));
	check(st.active && near(st.h, 0.8f, 1e-4f), "during the hold the view follows the flight heading");

	// The inertia mirror.
	Engage(st, 0.3f, 0.3f);
	OnCameraUpdate(st, true, 0.f, true, 0.f);
	check(st.view_offset == st.offset && near(st.offset, 0.3f, 1e-6f), "inert 0: the filtered offset is the offset exactly");
	OnCameraUpdate(st, true, -0.5f, true, 0.f);
	check(st.view_offset == st.offset, "a negative inert counts as 0");
	Engage(st, 0.3f, 0.3f);
	OnCameraUpdate(st, true, 0.7f, true, 0.f);
	check(near(st.view_offset, 0.3f * 0.3f, 1e-6f), "inert 0.7: the first update moves 30 percent of the way");
	for (int i = 0; i < 100; ++i) OnCameraUpdate(st, true, 0.7f, true, 0.f);
	check(near(st.view_offset, st.offset, 1e-5f), "inert 0.7 converges to the offset");
	OnCameraUpdate(st, true, 1.5f, true, 0.f);
	check(near(st.view_offset, st.offset, 1e-5f), "inert above 1 counts as 1 (no change)");
	// After the switch the tail ends exactly.
	Engage(st, 0.3f, 0.3f, 0.f);
	for (int i = 0; i < 100; ++i) OnCameraUpdate(st, true, 0.7f, true, 0.f);
	Idle(st, 0.f, false, false);
	{
		int frames = 0;
		while (st.view_offset != 0.f && frames < 1000)
		{
			OnCameraUpdate(st, true, 0.7f, true, 0.f);
			++frames;
		}
		check(st.view_offset == 0.f && frames < 100, "with inert 0.7 the filtered offset reaches 0 exactly after the switch");
	}
	// A lagged device direction plus the filtered offset draws h however the gameplay camera jumps: the camera
	// manager's direction d follows the camera yaw t with d += (1-k)(t-d), the bot steps t by -5 deg on every eighth
	// update, h stands, and the drawn heading d + view_offset must not move.
	{
		const float k = 0.7f;
		float t = 0.4f, d = 0.4f;
		Engage(st, 0.4f, 0.4f);
		OnCameraUpdate(st, true, k, true, t);
		const float drawn0 = d + st.view_offset;
		float drawn_err = 0.f;
		for (int step = 0; step < 4; ++step)
		{
			t -= 5.f * kDeg;
			for (int i = 0; i < 8; ++i)
			{
				d += (1.f - k) * (t - d);
				OnCameraUpdate(st, true, k, true, t);
				const float e = d + st.view_offset - drawn0;
				if (absf(e) > drawn_err) drawn_err = absf(e);
			}
		}
		check(drawn_err < 1e-5f, "a lagged direction plus the filtered offset stays on h over the camera's jumps");
	}

	printf(g_fail ? "FAILED\n" : "all passed\n");
	return g_fail;
}
