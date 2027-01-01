#pragma once
// The pure rule of the console variable tas_stamina_art_regen_true: the belt clock of CActor::UpdateArtefactsOnBelt.
//
// The belt artefacts restore power, health, bleeding and radiation from one accumulator of game time (Actor.cpp,
// g_actor_belt_update_time, ARTEFACTS_UPDATE_TIME 0.1 game seconds). Vanilla adds the actor's condition delta
// (CEntityCondition::fdelta_time, game seconds) while the sum is below 0.1 and returns; the call that finds the sum at or
// above 0.1 applies the sum and resets it without adding its own delta, so that call's game time is lost. With a constant
// per-update delta d, k is the smallest integer with k*d >= 0.1 and an artefact gives k/(k+1) of its rate per game second:
// half in lockstep (a 10 ms tick is 0.1 game s at the time factor 10, k=1), half under timeaccel (k=1), 2/3 at 125-200 fps,
// 3/4 at 250 fps, 3/4 to 4/5 at 300 fps, about 11/12 at 1000 fps (lockstep and 110-125 / 900-1035 fps measured 2026-12-06 with
// the Flash on l12u_sarcofag; the rest from the rule). Vanilla
// reaches the full rate only as the frame rate goes to infinity.
//
// tas_stamina_art_regen_true 0 is that vanilla rule, byte for byte. 1 counts the delta of every call: the delta is added
// first and the sum is applied as soon as it reaches 0.1, so an artefact gives its full rate per game second at any frame
// rate, lockstep tick or time factor (the limit of vanilla at a very high frame rate).
//
// No includes and no C library calls, so that the unit test builds it alone (xr_3da/tests/tas_art_regen_test.cpp).
// Float only: xrGame runs the x87 at 24-bit precision.

namespace tasartregen
{
	// ARTEFACTS_UPDATE_TIME of Actor.cpp: the game seconds the belt clock gathers before it applies them.
	const float c_update_time = 0.100f;

	// One belt clock step. acc is the accumulator (g_actor_belt_update_time), dt the actor's condition delta of this update
	// in game seconds, every_delta the value of tas_stamina_art_regen_true. Returns true when the belt artefacts apply their
	// restore speeds for apply_time game seconds now; acc is reset to 0 then. Returns false (apply_time 0) otherwise.
	inline bool Step(float& acc, float dt, bool every_delta, float& apply_time)
	{
		apply_time = 0.0f;
		if (every_delta)
		{
			acc += dt;
			if (acc < c_update_time)
				return false;
			apply_time = acc;
			acc = 0.0f;
			return true;
		}
		// Vanilla: the applying call's own dt is not added.
		if (acc < c_update_time)
		{
			acc += dt;
			return false;
		}
		apply_time = acc;
		acc = 0.0f;
		return true;
	}
}
