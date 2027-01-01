#pragma once

// The pure rules of the electra prediction (design 2026-12-06-tas-electra-prediction, E4): the stand-in actor radius of a
// predicted zone's strike in the frozen world, the band of strike powers it gives, the cut-off rule and the movement gates
// that the band of health and stamina can cross. No engine types: the game module (MosquitoBald.cpp, TasEdWorld.cpp)
// feeds it, and xr_3da/tests/tas_zone_band_test.cpp tests it.
//
// Words: "power" is the strike's power (CMosquitoBald::Affect); the actor's own power condition is called "stamina" here.

namespace tased {

// The body's part of the actor radius that CMosquitoBald::Affect subtracts from the feet's distance to the zone's centre.
// CActor::Radius is the visual's bound radius plus the active CWeapon's own Radius (Actor.cpp); the item's part is code (the
// weapon term, TasEdWorld.cpp weapon_term), the body's part is animated. The frozen world computes no bones (its visual
// radius is a stale 0.517 m), so a predicted strike subtracts kZoneBodyRadiusMid plus the weapon term instead, and the band
// kZoneBodyRadiusLo .. kZoneBodyRadiusHi says how far live may be from it.
// Evidence (playtests 2026-12-06, the route primain2 on Pripyat, bolt in hand, so no weapon term): the "zone affect" lines
// of the live Affect (the true run and Verify at real and fast pace) gave CActor::Radius 1.1905 to 1.2578 m; the powers of
// seven live runs at the Affect tick's feet distances (strike 1 9.7156 m on the ground, strike 2 8.9841 m airborne; the
// d= of the lines, identical live and frozen) imply 1.128 to 1.258 m. Midpoint 1.19 m; the band keeps 0.048 m below and
// 0.042 m above every sample. Strike 1's cut-off radius is 1.059 m, so its p_lo (0.0147) stays above the cut-off: no
// cut-off notice on primain2. Only the body hold types measured so far are covered (sprinting or airborne with the bolt);
// refine the three values from the "zone affect" lines (vis= is the body's part) of live runs with other items.
const float kZoneBodyRadiusLo  = 1.08f;
const float kZoneBodyRadiusMid = 1.19f;
const float kZoneBodyRadiusHi  = 1.30f;
// CMosquitoBald::Affect hits only when the power is above this.
const float kZoneStrikeMin     = 0.01f;
// The health and stamina a strike of power 1 can cost at most, for a strike that did not land in the prediction (so its
// own cost is not known): the actor's health_hit_part 1.0 and power_hit_part 0.1 (config/creatures/actor.ltx), immunities
// and outfit only lower them.
const float kZoneHealthPerPowerMax  = -1.0f;
const float kZoneStaminaPerPowerMax = -0.1f;

// The game's strike power (CCustomZone::Power and RelativePower): max_power * (1 - attenuation * (d / r)^2), 0 beyond r
// and never below 0, with d = max(feet distance - actor radius, 0).
inline float ZonePower(float max_power, float effective_radius, float attenuation, float feet_dist, float actor_radius)
{
	float d = feet_dist - actor_radius;
	if (d < 0.f) d = 0.f;
	if (effective_radius <= 0.f || effective_radius < d) return 0.f;
	const float k = d / effective_radius;
	float p = 1.f - attenuation * k * k;
	if (p < 0.f) p = 0.f;
	return max_power * p;
}

// The stand-in radii (the body's part plus the weapon term) and the strike powers they give: p_lo at the smallest radius
// (the actor farthest, the weakest strike), p_mid the prediction's, p_hi at the largest.
struct SZoneStrike { float p_lo, p_mid, p_hi; };
inline float ZoneStandInRadius(float weapon_term) { return kZoneBodyRadiusMid + weapon_term; }
inline SZoneStrike ZoneStrikeBand(float max_power, float effective_radius, float attenuation, float feet_dist, float weapon_term)
{
	SZoneStrike s;
	s.p_lo  = ZonePower(max_power, effective_radius, attenuation, feet_dist, kZoneBodyRadiusLo + weapon_term);
	s.p_mid = ZonePower(max_power, effective_radius, attenuation, feet_dist, kZoneBodyRadiusMid + weapon_term);
	s.p_hi  = ZonePower(max_power, effective_radius, attenuation, feet_dist, kZoneBodyRadiusHi + weapon_term);
	return s;
}

// Whether the strike exists differs across the band: the prediction strikes and live may not (MayMiss), or the prediction
// does not strike and live may (MayStrike).
enum EZoneEdge { eZoneEdgeNone = 0, eZoneEdgeMayMiss = 1, eZoneEdgeMayStrike = 2 };
inline bool ZoneStrikes(float power) { return power > kZoneStrikeMin; }
inline EZoneEdge ZoneEdge(const SZoneStrike& s)
{
	const bool lo = ZoneStrikes(s.p_lo), mid = ZoneStrikes(s.p_mid), hi = ZoneStrikes(s.p_hi);
	if (mid && !lo) return eZoneEdgeMayMiss;
	if (!mid && hi) return eZoneEdgeMayStrike;
	return eZoneEdgeNone;
}
// An edge changes the path when the hit (landed or not) would act on the movement on the tick it lands: CActor::HitSignal
// zeroes the velocity on the ground or at a wall, and CActor::Hit clears the sprint toggle (also airborne), which only a
// held +autosprint takes back within the tick. Otherwise only health and stamina differ: a mark.
inline bool ZoneEdgeUnvouches(EZoneEdge edge, bool ground_or_wall, bool sprint_without_autosprint)
{
	return edge != eZoneEdgeNone && (ground_or_wall || sprint_without_autosprint);
}

// The band of the actor's conditions over the predicted strikes: live minus predicted health lies in [health_lo, health_hi],
// stamina likewise. Each strike adds its own spread; regeneration is the same in both worlds.
struct SZoneCondBand { float health_lo, health_hi, stamina_lo, stamina_hi; };
inline float ZoneApplied(float power) { return ZoneStrikes(power) ? power : 0.f; }
// A strike's spread: the prediction applied ZoneApplied(p_mid), live applies some power between ZoneApplied(p_lo) and
// ZoneApplied(p_hi); per_power is the (negative) health or stamina cost of power 1.
inline void ZoneBandAdd(SZoneCondBand& b, const SZoneStrike& s, float health_per_power, float stamina_per_power)
{
	const float d_lo = ZoneApplied(s.p_lo) - ZoneApplied(s.p_mid);   // <= 0
	const float d_hi = ZoneApplied(s.p_hi) - ZoneApplied(s.p_mid);   // >= 0
	const float h1 = health_per_power * d_lo, h2 = health_per_power * d_hi;
	const float t1 = stamina_per_power * d_lo, t2 = stamina_per_power * d_hi;
	b.health_lo  += h1 < h2 ? h1 : h2;
	b.health_hi  += h1 < h2 ? h2 : h1;
	b.stamina_lo += t1 < t2 ? t1 : t2;
	b.stamina_hi += t1 < t2 ? t2 : t1;
}
inline bool ZoneBandEmpty(const SZoneCondBand& b)
{
	return b.health_lo == 0.f && b.health_hi == 0.f && b.stamina_lo == 0.f && b.stamina_hi == 0.f;
}

// A deterministic change of a condition in both worlds (design 2026-12-07-tas-eat-prediction, M4: a medkit's or a
// bandage's eat_health and eat_power): the predicted value v becomes clamp(v + delta, 0, vmax), live's v + off becomes
// clamp(v + off + delta, 0, vmax). The new offset of one band edge; the map is monotonic in off, so the edges map to the
// edges. A rise that reaches vmax narrows the band (at vmax in both worlds it is 0 there).
inline float ZoneBandEdgeShift(float v, float off, float delta, float vmax)
{
	float live = v + off + delta, pred = v + delta;
	if (live < 0.f) live = 0.f;
	if (live > vmax) live = vmax;
	if (pred < 0.f) pred = 0.f;
	if (pred > vmax) pred = vmax;
	return live - pred;
}
inline void ZoneBandShift(SZoneCondBand& b, float health, float health_delta, float health_max, float stamina, float stamina_delta, float stamina_max)
{
	b.health_lo  = ZoneBandEdgeShift(health, b.health_lo, health_delta, health_max);
	b.health_hi  = ZoneBandEdgeShift(health, b.health_hi, health_delta, health_max);
	b.stamina_lo = ZoneBandEdgeShift(stamina, b.stamina_lo, stamina_delta, stamina_max);
	b.stamina_hi = ZoneBandEdgeShift(stamina, b.stamina_hi, stamina_delta, stamina_max);
}

// The actor's movement gates (CActorCondition::IsLimping, IsCantSprint, IsCantWalk; thresholds of actor.ltx): each latches
// below its begin value and lets go above its end value.
struct SZoneGateParams { float limp_power_begin, limp_power_end, limp_health_begin, limp_health_end, sprint_begin, sprint_end, walk_begin, walk_end; };
struct SZoneGates { bool limping, cant_sprint, cant_walk; };
enum { eZoneGateLimping = 1, eZoneGateSprint = 2, eZoneGateWalk = 4 };
inline SZoneGates ZoneGateStep(const SZoneGateParams& g, SZoneGates s, float health, float stamina)
{
	if (stamina < g.limp_power_begin || health < g.limp_health_begin) s.limping = true;
	else if (stamina > g.limp_power_end && health > g.limp_health_end) s.limping = false;
	if (stamina < g.sprint_begin) s.cant_sprint = true;
	else if (stamina > g.sprint_end) s.cant_sprint = false;
	if (stamina < g.walk_begin) s.cant_walk = true;
	else if (stamina > g.walk_end) s.cant_walk = false;
	return s;
}
// The gates whose next decision from the latched state differs somewhere within the band around the predicted health and
// stamina (eZoneGate* bits). Each gate is monotonic in both values, so the band's corners bound it.
inline unsigned ZoneGatesDiffer(const SZoneGateParams& g, const SZoneGates& latched, float health, float stamina, const SZoneCondBand& b)
{
	const SZoneGates p = ZoneGateStep(g, latched, health, stamina);
	unsigned out = 0;
	const float hs[2] = { health + b.health_lo, health + b.health_hi };
	const float ss[2] = { stamina + b.stamina_lo, stamina + b.stamina_hi };
	for (int i = 0; i < 2; ++i)
		for (int j = 0; j < 2; ++j)
		{
			const SZoneGates c = ZoneGateStep(g, latched, hs[i], ss[j]);
			if (c.limping != p.limping) out |= eZoneGateLimping;
			if (c.cant_sprint != p.cant_sprint) out |= eZoneGateSprint;
			if (c.cant_walk != p.cant_walk) out |= eZoneGateWalk;
		}
	return out;
}
inline const char* ZoneGateName(unsigned bit)
{
	return bit == eZoneGateLimping ? "limping" : bit == eZoneGateSprint ? "no-sprint" : bit == eZoneGateWalk ? "no-walk" : "?";
}

}
