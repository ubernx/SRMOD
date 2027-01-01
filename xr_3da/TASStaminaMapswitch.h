#pragma once
// The pure rules of the console variable tas_stamina_mapswitch: a deterministic stamina credit on a map switch.
//
// Vanilla turns the wall time of a load into game time, so the actor's first condition update after a level change gets one
// big time step and regains stamina for it (about 0.05 power per wall second of load standing still). SRMOD removes the load
// time from game time for determinism (docs/tas-lockstep.md, "A load costs no game time"), and that removes the regain too.
// With tas_stamina_mapswitch 1 the actor's spawn on a level loaded from the level-change entry save credits the stamina it
// would regain standing still while that level loads, only when the load time was removed (otherwise vanilla already credits
// it). The load time is not the one this load took: each destination level has its own fixed load time, measured once on the
// reference PC and stored in c_level_loads, so the credit is deterministic. The credit is that load time turned into game
// time at the game's time factor (CreditGameSec). xrGame applies it in CActor::net_Spawn (Actor_Network.cpp), which also logs
// the measured wall time of the current load for comparison (diagnostic only, never part of the credit).
//
// No includes and no C library calls, so that the unit test builds them alone (xr_3da/tests/tas_stamina_mapswitch_test.cpp).
// Float only: xrGame runs the x87 at 24-bit precision.

namespace tasstamina
{
	// The fixed wall time of a full load of a level, in milliseconds, by its key (tasreload::LevelKey: ASCII lower-case letters
	// and digits only). Measured once on the reference PC (2026-11-28, the developer's PC): the "[tas] load:" line of a real
	// level change into that level, made by an editor start-state job from the Cordon save tas_srm_escape to the level's first
	// arrival point, median of 3 such loads, each the level's first load in its process except l01escape: every job loads the
	// Cordon base save first, so its l01escape load is the level's second (tools/tas_scenarios/stamina_levelloads.py).
	// A real changer, Bar to Garbage, measured 3823 ms against 3751 here. One line per level.
	struct SLevelLoad { const char* key; unsigned ms; };
	const SLevelLoad c_level_loads[] =
	{
		{ "l01escape",             4195 },
		{ "l02garbage",            3751 },
		{ "l03agroprom",           3644 },
		{ "l03uagrunderground",    2376 },
		{ "l04darkvalley",         3791 },
		{ "l04ulabx18",            2469 },
		{ "l05bar",                3151 },
		{ "l06rostok",             3216 },
		{ "l07military",           4526 },
		{ "l08yantar",             3215 },
		{ "l08ubrainlab",          2555 },
		{ "l10radar",              5599 },
		{ "l10ubunker",            2358 },
		{ "l11pripyat",            6172 },
		{ "l12stancia",            4361 },
		{ "l12stancia2",           4845 },
		{ "l12usarcofag",          2323 },
		{ "l12ucontrolmonolith",   2318 },
	};

	// The load time of a level that is not in c_level_loads (and of a null key): the median of the table.
	const unsigned c_default_load_ms = 3430;

	// The fixed load time of the level with this key: its c_level_loads entry, else c_default_load_ms.
	inline unsigned LoadMs(const char* level_key)
	{
		if (!level_key)
			return c_default_load_ms;
		for (unsigned i = 0; i < sizeof(c_level_loads) / sizeof(c_level_loads[0]); ++i) {
			const char* key = c_level_loads[i].key;
			unsigned n = 0;
			while (key[n] && key[n] == level_key[n])
				++n;
			if (key[n] == level_key[n])
				return c_level_loads[i].ms;
		}
		return c_default_load_ms;
	}

	// The game time a load of load_ms wall milliseconds turns into at the game's time factor; 0 when the factor is not positive.
	inline float CreditGameSec(unsigned load_ms, float time_factor)
	{
		if (!(time_factor > 0.0f))
			return 0.0f;
		return float(load_ms) * 0.001f * time_factor;
	}

	// A credit is due: the variable is on, single player, the actor is alive, the load time was removed from game time
	// (lockstep at the spawn; the replayer's held load clock alone leaves part of the load in game time) and the level was
	// loaded from the certified level-change entry save.
	inline bool ShouldCredit(bool enabled, bool single_player, bool alive, bool load_time_removed, bool certified)
	{
		return enabled && single_player && alive && load_time_removed && certified;
	}

	// The power after the credit: power + regen_per_game_sec * game_sec, at most power_max. A non-positive rate or span
	// credits nothing, and a power above power_max is never lowered.
	inline float CreditedPower(float power, float power_max, float regen_per_game_sec, float game_sec)
	{
		if (!(regen_per_game_sec > 0.0f) || !(game_sec > 0.0f))
			return power;
		const float credited = power + regen_per_game_sec * game_sec;
		if (credited > power_max)
			return power > power_max ? power : power_max;
		return credited;
	}
}
