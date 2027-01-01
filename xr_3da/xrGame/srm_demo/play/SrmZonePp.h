#pragma once

#include "SrmZoneSpawn.h"
#include "../../../srm_demo/dev/SrmReaderInterval.h"
#include <math.h>

namespace srmd { namespace play {

// The ordinary striking anomaly has its own persistent particle object. Several unrelated
// zones share its hit sound and blast. Neither of those accompanies a near miss.
inline bool SpringboardIdle(const char* name)
{
	return name && !strcmp(name, "anomaly2\\bold_idle");
}

inline float ZoneDistance2(const float* a, const float* b)
{
	const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
	return x * x + y * y + z * z;
}

inline float SpringboardRange2(const std::vector<SZoneSpawn>& zones, float outer)
{
	float largest = 0.f;
	for (const SZoneSpawn& zone : zones)
		if (zone.radius > largest) largest = zone.radius;
	const float range = largest * outer;
	return range * range;
}

// CZoneEffector compares the actor's feet to the object's origin, even for an
// offset or rotated collision box. Poisoning tests contact with the actual shape.
inline float ZoneFactor(float distance2, float radius, const SZoneProfile& profile, float frame_dt)
{
	const float from = radius * profile.inner, to = radius * profile.outer;
	if (!(distance2 < to * to && to > from && from >= 0.f)) return 0.f;
	const float distance = sqrtf(distance2);
	if (distance >= to) return 0.f;
	float f = (to - distance) / (to - from);
	if (f < .01f) f = .01f;
	if (f > 1.f) f = 1.f;
	// CPostprocessAnimatorLerp steps towards one with the recorded frame delta.
	f += frame_dt * (1.f - f);
	return f < 1.f ? f : 1.f;
}

// Each zone contributes independently, including a Springboard inside a radiation zone.
// Reconstruct this picture from its own interval so a seek needs no prior simulation.
template<class Reader, class Apply>
void ZonesAt(const SSrmInterval& iv, uint64_t t, float frame_dt, const Reader& reader, uint32_t level,
	const SZoneProfile& springboards, const SZoneProfile& radiation, Apply apply)
{
	float actor[3], rot[4];
	bool found = false;
	for (uint32_t i = 0; i < iv.puppets; ++i) {
		const SSrmPuppetTrack& p = iv.puppet[i];
		if (p.cls == PC_ACTOR && (p.flags & PUF_ACTOR) && Live(p.t0_us, p.t1_us, t) &&
			p.x_count && iv.x[p.x_first].t_us <= t && PuppetAt(iv, p, t, actor, rot)) {
			found = true;
			break;
		}
	}
	if (!found) return;

	// A radiation zone has no persistent sound or particle. A Geiger counter can
	// run outside the visible range, and two levels can share the same coordinates.
	if (level != UINT32_MAX) {
		for (const SZoneSpawn& zone : radiation.zones) {
			if (zone.level != level) continue;
			const float factor = ZoneFactor(ZoneDistance2(actor, zone.pos), zone.radius, radiation, frame_dt);
			if (factor > 0.f) apply(factor);
		}
	}

	if (springboards.zones.empty()) return;
	for (uint32_t i = 0; i < iv.effects; ++i) {
		const SSrmEffectTrack& fx = iv.effect[i];
		if (!Live(fx.t0_us, fx.t1_us, t)) continue;
		uint32_t kind = 0;
		const char* name = reader.DictString(fx.effect, &kind);
		if (kind != DK_PARTICLE || !SpringboardIdle(name)) continue;
		SSrmEffectState state;
		EffectAt(iv, fx, t, state);
		// Awaking stops the idle particles. The zone's camera effect continues through
		// the strike and recovery, while that same particle object still exists.
		if (state.parent >= iv.parents || state.play_us == INT64_MIN || state.play_us > int64_t(t)) continue;
		const float* pos = iv.parent[state.parent].matrix + 9;
		// Most idle particles are far beyond even the largest installed Springboard.
		const float distance2 = ZoneDistance2(actor, pos);
		if (!(distance2 < springboards.range2)) continue;
		float radius = 0.f;
		for (const SZoneSpawn& zone : springboards.zones) {
			if (!(ZoneDistance2(zone.pos, pos) < .01f * .01f)) continue;
			if (radius && radius != zone.radius) { radius = 0.f; break; }
			radius = zone.radius;
		}
		const float factor = ZoneFactor(distance2, radius, springboards, frame_dt);
		if (factor > 0.f) apply(factor);
	}
}

}} // namespace srmd::play
