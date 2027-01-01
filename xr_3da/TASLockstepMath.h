#ifndef TAS_LOCKSTEP_MATH_H
#define TAS_LOCKSTEP_MATH_H
#pragma once

// Pure tick math for TAS lockstep. No engine includes: also compiled by tests/tas_lockstep_math_test.cpp.
#include <stdint.h>

// Smallest QPC tick count whose ticks*1000/qpc_freq equals ms exactly: ceil(ms*freq/1000)
inline uint64_t tas_ms_to_ticks(uint32_t ms, uint64_t qpc_freq)
{
	unsigned long long prod = (unsigned long long)ms * (unsigned long long)qpc_freq;
	return (uint64_t)((prod + 999ULL) / 1000ULL);
}

// Same formula as CTimer::GetElapsed_ms: ticks*1000/qpc_freq
inline uint32_t tas_ticks_to_ms(uint64_t ticks, uint64_t qpc_freq)
{
	return (uint32_t)(((unsigned long long)ticks * 1000ULL) / (unsigned long long)qpc_freq);
}

// round(step_sec*steps*1000) as u32
inline uint32_t tas_tick_delta_ms(float step_sec, int steps)
{
	double ms = (double)step_sec * (double)steps * 1000.0;
	return (uint32_t)(ms + 0.5);
}

// The grid of a load's held clock (TASLoadClock.h). A load under the replayer starts its clock on the next whole
// multiple of this period above the clock before it, so that the clock at every load's first tick stands at the
// same distance from a multiple of the period. 2^17 ms (131 s) is longer than the 60 s and 90 s that a monster's
// rest state compares with the clock, and keeps the clock small enough for fTimeGlobal's precision over many loads.
const uint32_t c_tas_load_clock_period_ms = 1u << 17;

// The held clock of a load that starts at clock_ms: the next whole multiple of the period strictly above it. Beyond
// 0x7FFFFFFF ms the clock is not moved (the hold keeps clock_ms).
inline uint32_t tas_load_clock_ms(uint32_t clock_ms)
{
	const unsigned long long next = ((unsigned long long)clock_ms / c_tas_load_clock_period_ms + 1ULL) * c_tas_load_clock_period_ms;
	return next > 0x7FFFFFFFULL ? clock_ms : (uint32_t)next;
}

// The seeds of the game's generators per tick (TASLoadClock.h, the editor's frozen world). One function for every
// generator and every tick base: the tick passes through a mixing function (murmur3's finaliser, in which every
// input bit reaches every output bit), so that the k-th draw of successive ticks does not form the regular pattern
// a seed linear in the tick gives a linear congruential generator; each generator has its own stream constant, so
// that two generators seeded on one tick do not run in step.
const uint32_t c_tas_seed_stream_random		= 0x52414E44u;	// ::Random (xrCore)
const uint32_t c_tas_seed_stream_crt		= 0x43525452u;	// the C runtime's rand(), the scripts' math.random
// The AI's own generators (TASLoadClock.h): the key is an object's ID, a hash or a count instead of a tick.
const uint32_t c_tas_seed_stream_sound_player		= 0x534E5050u;	// CSoundPlayer, key: the creature's ID
const uint32_t c_tas_seed_stream_sound_collection	= 0x534E4343u;	// CSoundPlayer::CSoundCollection, key: a hash of its parameters
const uint32_t c_tas_seed_stream_alife				= 0x414C4946u;	// the ALife simulator's CRandom32, key: 0
const uint32_t c_tas_seed_stream_spawns				= 0x53504157u;	// the spawn registry's CRandom, key: 0
const uint32_t c_tas_seed_stream_server_object		= 0x53454F42u;	// CSE_ALifeObject, key: its creation's count since the load
const uint32_t c_tas_seed_stream_look_out			= 0x4C4F4F4Bu;	// the stalkers' look-out actions, key: the stalker's ID
const uint32_t c_tas_seed_stream_random32			= 0x52463332u;	// ::Random32 (xrGame), key: 0, when a load makes its ALife simulator
// The spin of the actor's throws in lockstep (design 2026-11-27-tas-physics-prediction, 4.4), key: the physics world's scheduled
// steps since its last ResetPhase, in the live world and in the editor's frozen world alike.
const uint32_t c_tas_seed_stream_throw_spin			= 0x5350494Eu;	// 'SPIN': CMissile::activate_physic_shell and the ghost projectiles

inline uint32_t tas_mix32(uint32_t x)
{
	x ^= x >> 16;
	x *= 0x85EBCA6Bu;
	x ^= x >> 13;
	x *= 0xC2B2AE35u;
	x ^= x >> 16;
	return x;
}

inline uint32_t tas_tick_seed(uint64_t tick, uint32_t stream)
{
	return tas_mix32(((uint32_t)tick ^ (uint32_t)(tick >> 32)) * 0x9E3779B1u ^ stream);
}

#endif // TAS_LOCKSTEP_MATH_H
