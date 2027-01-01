// StrafeSmoothCam.h - the pure tracker behind the console variable tas_strafebot_smoothcam.
//
// While the strafebot steers a jump it writes the camera yaw on every tick, in a staircase: it holds, then steps
// by 3 degrees or more, and its first write of a jump can be a large turn. With tas_strafebot_smoothcam on, the
// render draws the first-person view from a second, "smooth" camera
// (see the design). Gameplay keeps the bot's camera; only the
// render pass is turned.
//
// The smooth view looks where the actor flies (user decision 2026-11-29, after a view that followed the bot's turn
// circled around through the backward strafing axis). It never uses the
// bot's yaw. Its heading h is in camera-yaw radians (yaw = atan2(dir.x, dir.z), the CCameraFirstEye convention), and
// its target is the heading of the actor's horizontal velocity, atan2(vel.x, vel.z). Below kMinSpeed the target keeps
// its previous value (the heading of a near-zero velocity is noise). The game kills the speed on landing, but only for
// one to three updates: then the actor walks along the held keys relative to the bot's camera, and the view turns to
// that ground heading within about kFollowSeconds, so in a bunny-hop chain it swings towards the bot's camera at every
// landing (measured 2026-11-29: about 65 degrees within 60 to 80 ms).
//
// The bot's first write engages the view: h starts at the real camera yaw the bot found before that write (the view
// was the real camera until then, so it does not jump) with no rate, and the target is the flight heading. On every
// strafebot update while the view is engaged, h follows the target with a critically damped second-order filter,
// x'' = -w^2 x - 2 w x' on the wrapped error x = h - target, advanced by the update's game time with its exact closed
// form (the target held over the update). A step of the target is reached with no overshoot, 99 percent of it after
// kFollowSeconds (w = kSettle / kFollowSeconds); a target that turns steadily at rate r is followed with a lag of
// 2 r / w. The error is wrapped, so the view always turns the short way, never more than 180 degrees.
//
// When the bot stops writing (landing, key release, hit, bot switched off) the view stays engaged until the actor has
// stood on the ground for tas_strafebot_smoothcam_fadetime milliseconds of game time and then switches to the real
// camera at once (the user accepted that one switch); with the fade time 0 the switch comes on the first update
// without a write, airborne or not. The hold counts ground time only (play-test finding 2026-11-29: a hold counted
// from the landing update ran on through the press of the next jump and the update after it, which come before the
// bot's first write of the next hop). The first update without a write starts the hold; its time 0 is the first update
// after that on the ground (not airborne). On a landing that is the update after the landing update: the bot stops on
// the landing update because the physics jump state is already clear there (good ground contact clears it inside that
// step), but the airborne state still says in the air for that one update. After time 0 every update on the ground
// adds its game time, and the time stands still (it is kept, not restarted) on airborne updates and while a new jump
// is being started (the physics jump state turns true on the update after a jump is accepted, before the actor leaves
// the ground). A jump state seen on the ground after the actor was airborne is the leftover of the jump that just
// landed, not a new one: the physics clears it only on good ground contact, so on ground steeper than about 45 degrees
// it stays set, and it counts as ground until it clears (the "stale" flag). Short airborne flickers on stairs or bumpy
// ground therefore only pause the hold. Known limit: a jump accepted on steep ground after the actor stood there
// outside a jump, where the actor never leaves the ground, keeps the jump state set and so pauses the hold until it
// clears. A write during the hold (the next hop of a bunny-hop chain, or steering resumed in the air) ends the hold
// and the view goes on following, so a fade time longer than the time the actor stands on the ground before the next
// jump keeps the smooth view for the whole chain. A steered jump after the switch engages again from the real camera.
//
// The view only turns about the world up axis: the pitch is never touched, and while the view is engaged no other yaw
// change (mouse, replayer look holds, the recoil the weapon writes into the camera yaw) turns it; it looks where the
// actor moves. The camera effectors, the shot's visual kick included, still reach the drawn view. The render offset is therefore
// taken at the actor's camera update from the camera yaw of that moment (OnCameraUpdate): offset = h - camera yaw,
// render yaw = gameplay camera yaw + offset = h, whatever turned the gameplay camera between the strafebot update and
// the render. The camera manager smooths its direction per update (CCameraManager::Update: new = inert*old +
// (1-inert)*target); OnCameraUpdate runs the offset through the same filter, so that the render offset on top of a
// lagged device direction draws the same smoothing of h and not a decaying counter-wobble of the gameplay camera's
// turns. The render uses that filtered value (RenderOffset).
//
// Strafebot.cpp drives it once per strafebot update (OnBotTick) and once per actor camera-manager update
// (OnCameraUpdate); device.cpp reads RenderOffset through Strafebot.cpp. The state is plain old data, so the
// editor savestate copies it as bytes in its cosmetic view chunk (StrafebotSmoothCamStateSave), apart from the
// hashed strafebot state block: a checkpoint compares equal with the variable on or off.
//
// No engine includes, only <math.h> (expf, atan2f, sqrtf), so that the unit test builds it alone
// (xr_3da/tests/strafe_smoothcam_test.cpp). Float only, like the rest of the strafebot.

#ifndef XR_3DA_STRAFE_SMOOTHCAM_H_INCLUDED
#define XR_3DA_STRAFE_SMOOTHCAM_H_INCLUDED
#pragma once

#include <math.h>

namespace strafe_smoothcam
{
	static const float kPi = 3.1415926535897932384626433832795f;		// xrCore PI, the same float
	static const float kTwoPi = 6.2831853071795864769252867665590f;	// xrCore PI_MUL_2, the same float
	// w * kFollowSeconds: (1 + x) e^-x = 0.01 at x = 6.6384, so a step of the target (error e, rate 0) has decayed to
	// 1 percent of e, that is 99 percent of the step is shown, after kFollowSeconds.
	static const float kSettle = 6.6384f;
	// The settling time of the view's follow of the flight heading in game seconds (an internal constant, not a
	// console variable).
	static const float kFollowSeconds = 0.10f;
	// Below this horizontal speed in m/s the flight heading is not taken: the target keeps its previous value.
	static const float kMinSpeed = 0.5f;
	// The longest game time one update advances the filter: a longer hitch counts as this much.
	static const float kMaxDt = 1.f;
	// Hold lengths are met within this many seconds of counted ground time, so that a hold of 300 ms at 10 ms updates
	// ends 30 ground updates after the hold's time 0 (the first ground update after steering ended) even when the
	// float sum of the 30 deltas comes out a hair below 0.3.
	static const float kHoldTolerance = 1e-4f;
	// Below this the filtered offset of an offset that is back at 0 is set to 0 exactly, so that the inertia
	// tail ends and the render swap stops.
	static const float kViewSnap = 1e-6f;
	// Angles beyond this many radians are not camera yaws: they (and NaN) wrap to 0 instead of looping.
	static const float kWrapLimit = 1024.f;

	struct State
	{
		bool active;		// the smooth view is engaged: the render draws h
		float h;			// the smooth view's heading in camera-yaw radians, (-pi, pi]
		float rate;			// rate of change of h in radians per game second (the filter's velocity)
		float target;		// the last flight heading taken (horizontal speed at least kMinSpeed), (-pi, pi]
		float offset;		// render offset in camera-yaw radians, (-pi, pi]: h - the camera yaw of the last camera
							// update, 0 while not engaged
		float view_offset;	// offset after the camera-manager inertia mirror; the render uses this one
		bool steering;		// the bot wrote the yaw on the last tick
		float held;			// game seconds of ground time counted since the hold's time 0 (the fade time)
		bool stale;			// the actor was airborne (or the bot wrote) since it last stood on the ground outside a
							// jump: a jump state seen on the ground now is the leftover of the jump that landed
		bool waiting;		// steering ended and the hold waits for its time 0, the first update on the ground
	};

	// Wraps an angle into (-pi, pi]. Camera yaws lie in (-2pi, 0] or close to it, so the loops run at most a few times.
	static inline float Wrap(float a)
	{
		if (!(a > -kWrapLimit && a < kWrapLimit)) return 0.f;
		while (a > kPi) a -= kTwoPi;
		while (a <= -kPi) a += kTwoPi;
		return a;
	}

	static inline void Reset(State& st)
	{
		st.active = false;
		st.h = 0.f;
		st.rate = 0.f;
		st.target = 0.f;
		st.offset = 0.f;
		st.view_offset = 0.f;
		st.steering = false;
		st.held = 0.f;
		st.stale = false;
		st.waiting = false;
	}

	// The flight heading of the horizontal velocity (vel_x, vel_z) into out, camera-yaw radians; false (out
	// unchanged) below kMinSpeed or for a velocity that is not finite.
	static inline bool FlightHeading(float vel_x, float vel_z, float& out)
	{
		const float speed2 = vel_x * vel_x + vel_z * vel_z;
		if (!(speed2 >= kMinSpeed * kMinSpeed && speed2 < 1e12f)) return false;
		out = Wrap(atan2f(vel_x, vel_z));
		return true;
	}

	// The view switches to the real camera: the smooth view is disengaged and the render offset is 0 at once.
	static inline void Disengage(State& st)
	{
		st.active = false;
		st.h = 0.f;
		st.rate = 0.f;
		st.target = 0.f;
		st.offset = 0.f;
		st.held = 0.f;
		st.waiting = false;
	}

	// One step of the view's follow: the target from the velocity, then h advanced over dt towards it.
	static inline void Follow(State& st, float vel_x, float vel_z, float dt)
	{
		FlightHeading(vel_x, vel_z, st.target);
		// The filter runs on game time only; a hitch counts as at most kMaxDt.
		if (!(dt > 0.f)) return;
		if (dt > kMaxDt) dt = kMaxDt;
		// The exact step of x'' = -w^2 x - 2 w x' over dt on the wrapped error x = h - target (the target held over
		// the update, so x' is the rate of h): with b = v0 + w x0, x(dt) = (x0 + b dt) e^-w dt and
		// v(dt) = (v0 - w b dt) e^-w dt.
		const float w = kSettle / kFollowSeconds;
		const float e = Wrap(st.h - st.target);
		const float ex = expf(-w * dt);
		const float b = st.rate + w * e;
		const float e1 = (e + b * dt) * ex;
		const float v1 = (st.rate - w * b * dt) * ex;
		st.h = Wrap(st.target + e1);
		st.rate = (v1 > -kWrapLimit && v1 < kWrapLimit) ? v1 : 0.f;
	}

	// Once per strafebot update, on every path of the update. enabled: tas_strafebot_smoothcam. wrote: the bot
	// wrote the camera yaw on this tick (yaw_before is the camera yaw it found before the write). vel_x, vel_z: the
	// actor's horizontal velocity on this update (0 without an actor: the target is kept). hold:
	// tas_strafebot_smoothcam_fadetime in seconds. dt: the game time of this update (Device.fTimeDelta, 0 while paused
	// or held, so nothing moves then). airborne, jumping: the actor's physics airborne and jump state on this update
	// (both false without an actor). Disabled, everything is forgotten.
	static inline void OnBotTick(State& st, bool enabled, bool wrote, float yaw_before, float vel_x, float vel_z,
		float hold, float dt, bool airborne, bool jumping)
	{
		if (!enabled)
		{
			Reset(st);
			return;
		}
		bool new_jump = false;
		if (wrote)
		{
			// The first write engages the view at the real camera the bot found: no jump at the write.
			if (!st.active)
			{
				st.active = true;
				st.h = Wrap(yaw_before);
				st.rate = 0.f;
				st.target = st.h;
				FlightHeading(vel_x, vel_z, st.target);
			}
			// A write during the hold ends it; the view goes on following.
			st.steering = true;
			st.held = 0.f;
			st.waiting = false;
			// The bot writes only in the air, so a jump state seen on the ground after this belongs to this jump.
			st.stale = true;
		}
		else
		{
			// A jump state seen on the ground is a new jump being started only when the actor has stood on the
			// ground outside a jump since it was last airborne; otherwise it is the leftover of the jump that just
			// landed.
			new_jump = !airborne && jumping && !st.stale;
			if (airborne) st.stale = true;
			else if (!jumping) st.stale = false;
			// No write: the steered jump ended (or none ran). The hold starts on the first update without a write
			// (the landing update, still reported airborne) and waits there for its time 0, the first update on the
			// ground.
			if (st.steering)
			{
				st.steering = false;
				st.held = 0.f;
				st.waiting = true;
			}
		}
		if (!st.active)
		{
			st.held = 0.f;
			st.waiting = false;
			return;
		}
		Follow(st, vel_x, vel_z, dt);
		if (wrote) return;
		// With a fade time of 0 the view switches to the real camera on the first update without a write, airborne
		// or not.
		if (!(hold > 0.f))
		{
			Disengage(st);
			return;
		}
		// Waiting for time 0: airborne updates (the landing update, the rest of a flight whose steering ended in
		// the air) do nothing; the first update on the ground is time 0 and adds no game time. After it the time
		// is never started again.
		bool time_zero = false;
		if (st.waiting)
		{
			if (airborne) return;
			st.waiting = false;
			st.held = 0.f;
			time_zero = true;
		}
		// Airborne (a steered jump that ended in the air, an unsteered jump or a fall, a flicker on stairs) or a
		// new jump being started: the time stands still and is kept, and it runs on once the actor is back on the
		// ground.
		if (!time_zero && (airborne || new_jump)) return;
		if (!time_zero && dt > 0.f && dt < kWrapLimit) st.held += dt;
		// Once the fade time is up the view switches to the real camera at once.
		if (st.held + kHoldTolerance >= hold) Disengage(st);
	}

	// Once per update of the actor's camera manager, with the inertia that update used (psCamInert, or 0 when the
	// camera's direction is rigid): the render offset from the camera yaw of this update (has_camera false without
	// an actor: offset 0), then the mirror of vDirection.inertion. With inert 0 the filtered offset is the offset
	// exactly. Disabled, everything is forgotten.
	static inline void OnCameraUpdate(State& st, bool enabled, float inert, bool has_camera, float camera_yaw)
	{
		if (!enabled)
		{
			Reset(st);
			return;
		}
		st.offset = (st.active && has_camera) ? Wrap(st.h - camera_yaw) : 0.f;
		if (!(inert > 0.f))
		{
			st.view_offset = st.offset;
			return;
		}
		if (inert > 1.f) inert = 1.f;
		st.view_offset = Wrap(st.view_offset + (1.f - inert) * Wrap(st.offset - st.view_offset));
		if (st.offset == 0.f && st.view_offset < kViewSnap && -st.view_offset < kViewSnap)
			st.view_offset = 0.f;
	}

	// The yaw offset the render applies now, in camera-yaw radians.
	static inline float RenderOffset(const State& st)
	{
		return st.view_offset;
	}
}

#endif // XR_3DA_STRAFE_SMOOTHCAM_H_INCLUDED
