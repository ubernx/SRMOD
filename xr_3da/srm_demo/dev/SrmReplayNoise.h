#pragma once

#include "../SRMFrameHost.h"

inline bool SrmReplayNoiseShift(float noise_fps, u32 width, u32 height, u32& shift_w, u32& shift_h)
{
	const SSrmFramePlan* plan = g_srm_frame_plan;
	const u32 flags = SRM_FRAME_WORLD | SRM_FRAME_SEED_RANDOM;
	if (!plan || (plan->flags & flags) != flags)
		return false;

	// Even a silent noise track goes through this pass for duality. Never
	// advance the live noise clock with its recorded (possibly zero) rate.
	// Count in integers to retain 10 ms boundaries in long takes on x87.
	const u32 milli_hz = u32(clampr(noise_fps - EPS_S, 0.f, 1000.f) * 1000.f + .5f);
	const u64 tick = u64(plan->show_global_us) * milli_hz / 1000000000;

	// Mix the tick alone so pauses, seeks and render subframes share the same offsets.
	u64 hash = tick + 0x9e3779b97f4a7c15ULL;
	hash = (hash ^ (hash >> 30)) * 0xbf58476d1ce4e5b9ULL;
	hash = (hash ^ (hash >> 27)) * 0x94d049bb133111ebULL;
	hash ^= hash >> 31;
	shift_w = u32(hash) % (width ? width : 1);
	shift_h = u32(hash >> 32) % (height ? height : 1);
	return true;
}
