// Standalone unit test for core/TasEdZoneBand.h (design 2026-12-06-tas-electra-prediction, Z4; not part of any vcxproj).
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "core/TasEdZoneBand.h"

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

static bool near(double a, double b, double eps)
{
	const double d = a - b;
	return d <= eps && -d <= eps;
}

int main()
{
	using namespace tased;
	// Pripyat's enlarged electra pri_zone_witches_galantine: max power 0.99626, sphere 11.6 m, effective radius 0.75.
	const float maxp = 0.99626f, r = 11.6f * 0.75f, att = 1.f;

	check(kZoneBodyRadiusLo < kZoneBodyRadiusMid && kZoneBodyRadiusMid < kZoneBodyRadiusHi, "the band's radii are ordered");
	// Every live CActor::Radius measured or implied so far (round 2 playtest: 7 live runs, "zone affect" lines 1.1905 .. 1.2578,
	// implied by the powers 1.128 .. 1.258) lies inside the band.
	check(kZoneBodyRadiusLo <= 1.128f && kZoneBodyRadiusHi >= 1.258f, "the band covers the measured 1.128 .. 1.258 m");

	// The game's formula.
	check(ZonePower(maxp, r, att, 0.5f, 1.19f) == maxp, "feet within the radius: full power");
	check(ZonePower(maxp, r, att, 20.f, 1.19f) == 0.f, "beyond the effective radius: nothing");
	check(near(ZonePower(maxp, r, att, 9.0f, 0.9f), maxp * (1.0 - (8.1 / 8.7) * (8.1 / 8.7)), 1e-5), "scrape worked number: 9.0 m, R 0.9");
	check(near(ZoneStandInRadius(0.f), 1.19, 1e-6) && near(ZoneStandInRadius(0.25f), 1.44, 1e-6), "stand-in = body mid + weapon term");

	// The feet distances are the Affect tick's (A2), as the "zone affect" lines of both worlds print them (d=; identical live
	// and frozen in the round 2 playtest): strike 1 9.7156 m, strike 2 8.9841 m. The live powers are the extremes of 7 runs.
	// Strike 2 of primain2 (airborne): well inside the band, no edge.
	{
		const SZoneStrike s = ZoneStrikeBand(maxp, r, att, 8.9841f, 0.f);
		check(s.p_lo < s.p_mid && s.p_mid < s.p_hi, "powers ordered lo < mid < hi");
		check(s.p_lo <= 0.183813f && 0.210270f <= s.p_hi, "strike 2: the band holds every live power 0.183813 .. 0.210270");
		check(ZoneEdge(s) == eZoneEdgeNone, "strike 2: no edge");
	}
	// Strike 1 (ground): the whole band strikes, the smallest radius barely (p_lo 0.0147; the cut-off is at a radius of
	// 1.059 m there, 0.021 m below kZoneBodyRadiusLo).
	{
		const SZoneStrike s = ZoneStrikeBand(maxp, r, att, 9.7156f, 0.f);
		check(ZoneStrikes(s.p_lo) && s.p_lo < 0.02f && s.p_mid > 0.03f && s.p_mid < 0.05f, "strike 1: p_lo just above the cut-off, p_mid 0.04");
		check(s.p_lo <= 0.027042f && 0.054709f <= s.p_hi, "strike 1: the band holds every live power 0.027042 .. 0.054709");
		check(ZoneEdge(s) == eZoneEdgeNone, "strike 1: no edge");
	}
	// 9.80 m: the smallest radius gives no strike, the prediction's does: the cut-off edge.
	{
		const SZoneStrike s = ZoneStrikeBand(maxp, r, att, 9.80f, 0.f);
		check(!ZoneStrikes(s.p_lo) && ZoneStrikes(s.p_mid) && ZoneStrikes(s.p_hi), "9.80 m: the band crosses the cut-off");
		check(ZoneEdge(s) == eZoneEdgeMayMiss, "9.80 m: may miss live");
		check(ZoneEdgeUnvouches(ZoneEdge(s), true, false), "the edge on the ground: unvouching");
		check(!ZoneEdgeUnvouches(ZoneEdge(s), false, false), "the same edge airborne without sprint loss: a mark");
		check(ZoneEdgeUnvouches(ZoneEdge(s), false, true), "airborne but sprinting without +autosprint: unvouching");
	}
	// Farther out: no predicted strike but the largest radius strikes.
	{
		const SZoneStrike s = ZoneStrikeBand(maxp, r, att, 9.86f, 0.f);
		check(ZoneEdge(s) == eZoneEdgeMayStrike, "9.86 m: may strike live");
		const SZoneStrike f = ZoneStrikeBand(maxp, r, att, 10.5f, 0.f);
		check(ZoneEdge(f) == eZoneEdgeNone && f.p_hi == 0.f, "10.5 m: nothing in the whole band");
	}
	// The weapon term moves the whole band.
	{
		const SZoneStrike a = ZoneStrikeBand(maxp, r, att, 9.5f, 0.f), b = ZoneStrikeBand(maxp, r, att, 9.75f, 0.25f);
		check(near(a.p_mid, b.p_mid, 1e-6) && near(a.p_lo, b.p_lo, 1e-6), "the weapon term adds to every radius");
	}

	// The condition band.
	{
		SZoneCondBand b = { 0.f, 0.f, 0.f, 0.f };
		check(ZoneBandEmpty(b), "an empty band");
		const SZoneStrike s = { 0.18f, 0.19f, 0.21f };
		ZoneBandAdd(b, s, -0.495f, -0.04f);
		check(near(b.health_lo, -0.495 * 0.02, 1e-6) && near(b.health_hi, 0.495 * 0.01, 1e-6), "health: live costs up to 0.02 more, 0.01 less");
		check(near(b.stamina_lo, -0.04 * 0.02, 1e-6) && near(b.stamina_hi, 0.04 * 0.01, 1e-6), "stamina likewise");
		SZoneCondBand c = { 0.f, 0.f, 0.f, 0.f };
		const SZoneStrike miss = { 0.005f, 0.03f, 0.05f };
		ZoneBandAdd(c, miss, -0.5f, -0.04f);
		check(near(c.health_hi, 0.015, 1e-6) && near(c.health_lo, -0.01, 1e-6), "may miss: live may keep the whole predicted cost");
		SZoneCondBand d = { 0.f, 0.f, 0.f, 0.f };
		const SZoneStrike may = { 0.f, 0.008f, 0.02f };
		ZoneBandAdd(d, may, kZoneHealthPerPowerMax, kZoneStaminaPerPowerMax);
		check(near(d.health_lo, -0.02, 1e-6) && d.health_hi == 0.f, "may strike: live may cost up to the largest power");
	}

	// The gates (actor.ltx: limping power 0.1/0.2, health 0.1/0.2; sprint 0.2/0.3; walk 0.01/0.1).
	{
		const SZoneGateParams g = { 0.1f, 0.2f, 0.1f, 0.2f, 0.2f, 0.3f, 0.01f, 0.1f };
		SZoneGates s = { false, false, false };
		s = ZoneGateStep(g, s, 0.5f, 0.15f);
		check(!s.limping && s.cant_sprint && !s.cant_walk, "stamina 0.15: no sprint, no limping");
		s = ZoneGateStep(g, s, 0.5f, 0.25f);
		check(s.cant_sprint, "hysteresis: 0.25 keeps no-sprint latched");
		s = ZoneGateStep(g, s, 0.5f, 0.31f);
		check(!s.cant_sprint, "above 0.3 sprint comes back");
		const SZoneGates none = { false, false, false };
		SZoneCondBand b = { -0.02f, 0.01f, -0.002f, 0.001f };
		check(ZoneGatesDiffer(g, none, 0.5f, 0.5f, b) == 0, "far from every gate: nothing differs");
		check(ZoneGatesDiffer(g, none, 0.11f, 0.5f, b) == eZoneGateLimping, "health 0.11 - 0.02 may limp");
		check(ZoneGatesDiffer(g, none, 0.5f, 0.2015f, b) == eZoneGateSprint, "stamina 0.2015 - 0.002 may lose sprint");
		const SZoneGates limp = { true, false, false };
		check(ZoneGatesDiffer(g, limp, 0.205f, 0.5f, b) == eZoneGateLimping, "latched limping: 0.205 - 0.02 may stay limping");
		check(ZoneGatesDiffer(g, limp, 0.15f, 0.5f, b) == 0, "latched limping inside the hysteresis: the same");
		check(ZoneGateName(eZoneGateLimping)[0] == 'l' && ZoneGateName(eZoneGateSprint)[0] == 'n', "gate names");
	}

	// An eat moves the band (design 2026-12-07-tas-eat-prediction, M4): below the maximum the offsets stay; a rise that
	// reaches the maximum narrows the band, and at the maximum in both worlds it is empty.
	{
		const SZoneGateParams g = { 0.1f, 0.2f, 0.1f, 0.2f, 0.2f, 0.3f, 0.01f, 0.1f };
		const SZoneGates none = { false, false, false };
		SZoneCondBand b = { -0.04f, 0.02f, -0.004f, 0.002f };
		check(ZoneGatesDiffer(g, none, 0.12f, 0.5f, b) == eZoneGateLimping, "before the medkit: health 0.12 - 0.04 may limp");
		SZoneCondBand m = b;
		ZoneBandShift(m, 0.12f, 0.5f, 1.f, 0.5f, 0.f, 1.f);
		check(near(m.health_lo, -0.04, 1e-6) && near(m.health_hi, 0.02, 1e-6) && near(m.stamina_lo, -0.004, 1e-6), "below the maximum the offsets stay");
		check(ZoneGatesDiffer(g, none, 0.62f, 0.5f, m) == 0, "after the medkit: health 0.62 - 0.04 straddles no gate");
		SZoneCondBand top = b;
		ZoneBandShift(top, 0.6f, 0.5f, 1.f, 0.999f, 0.f, 1.f);
		check(top.health_lo == 0.f && top.health_hi == 0.f, "health at the maximum in both worlds: the health band is empty");
		check(near(top.stamina_lo, -0.004, 1e-6) && near(top.stamina_hi, 0.001, 1e-6), "stamina 0.999 + 0.002 clamps at 1: the upper edge narrows");
		SZoneCondBand part = b;
		ZoneBandShift(part, 0.5f, 0.49f, 1.f, 0.5f, 0.f, 1.f);
		check(near(part.health_lo, -0.04, 1e-6) && near(part.health_hi, 0.01, 1e-6), "predicted 0.99: live 0.95..1.0 (clamped), the upper edge narrows to +0.01");
		check(near(ZoneBandEdgeShift(0.3f, -0.01f, 0.f, 1.f), -0.01, 1e-6), "a zero delta keeps an edge below the maximum");
		SZoneCondBand e = { 0.f, 0.f, 0.f, 0.f };
		ZoneBandShift(e, 0.3f, 0.5f, 1.f, 0.3f, 0.1f, 1.f);
		check(ZoneBandEmpty(e), "an empty band stays empty");
	}

	printf("%s\n", g_fail ? "FAILED" : "PASSED");
	return g_fail;
}
