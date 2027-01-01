// A legacy interval with no camera PP: restore the stock Springboard's proximity factor.
// Build with the reader sources and the two compiler modes documented in srm_reader_test.cpp.
#include <float.h>
#include <stdio.h>
#include "xrGame/srm_demo/play/SrmZonePp.h"

using namespace srmd;
using namespace srmd::play;

static int checks = 0, failed = 0;
static void check(bool result, const char* message)
{
	++checks;
	if (!result) {
		++failed;
		printf("FAIL: %s\n", message);
	}
}

struct SDict
{
	const char* DictString(uint32_t id, uint32_t* kind) const
	{
		*kind = id == 4 ? DK_SOUND : DK_PARTICLE;
		switch (id) {
		case 1: case 4: return "anomaly2\\bold_idle";
		case 2: return "anomaly2\\gravity_idle";
		case 3: return "anomaly2\\bold_idle_sarkofag";
		case 5: return "anomaly2\\bold_hit";
		default: return nullptr;
		}
	}
};

struct SFixture
{
	SSrmInterval iv = {};
	SSrmPuppetTrack actor = {};
	SSrmXSample x[5] = {
		{0, {12.f, 2.f, 3.f}, {0, 0, 0, 1}, 0},
		{100000, {7.f, 2.f, 3.f}, {0, 0, 0, 1}, 0},
		{120000, {5.f, 2.f, 3.f}, {0, 0, 0, 1}, 0},
		{140000, {5.f, 2.f, 3.f}, {0, 0, 0, 1}, 0},
		{200000, {0.f, 2.f, 3.f}, {0, 0, 0, 1}, 0},
	};
	SSrmEffectTrack fx[2] = {};
	SSrmEffectEvent events[6] = {
		{0, FX_PARENT, 0},
		{1000, FX_PLAY, 0},
		{130000, FX_STOP, 1},
		{180000, FX_PLAY, 0},
		{250000, FX_DESTROY, 0},
		{0, FX_PARENT, 1},
	};
	SSrmParent parents[2] = {
		{{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 2, 3}, {0, 0, 0}, EPF_XFORM},
		{{1, 0, 0, 0, 1, 0, 0, 0, 1, 3, 2, 3}, {0, 0, 0}, EPF_XFORM},
	};
	std::vector<SZoneSpawn> zones = { {{0.f, 2.f, 3.f}, 4.f} };

	SFixture()
	{
		iv.t1_us = 300000;
		actor.id = 1;
		actor.cls = PC_ACTOR;
		actor.flags = PUF_ACTOR;
		actor.t1_us = iv.t1_us;
		actor.x_count = 5;
		iv.puppet = &actor; iv.puppets = 1;
		iv.x = x; iv.xs = 5;
		fx[0] = {1, 1, 0, 0, 250000, INT64_MIN, 0, 5};
		fx[1] = {2, 1, EFF_PLAYING, 0, 250000, -1000, 5, 1};
		iv.effect = fx; iv.effects = 1;
		iv.effect_event = events; iv.effect_events = 6;
		iv.parent = parents; iv.parents = 2;
	}

	std::vector<float> At(uint64_t t, float dt = 0.f) const
	{
		std::vector<float> result;
		const SZoneProfile springs = { .2f, 2.7f, zones, SpringboardRange2(zones, 2.7f) };
		ZonesAt(iv, t, dt, SDict(), UINT32_MAX, springs, {},
			[&](float f) { result.push_back(f); });
		return result;
	}
};

static bool one(const std::vector<float>& values, float f)
{
	return values.size() == 1 && fabsf(values[0] - f) < .00001f;
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	SFixture moving;
	check(moving.At(1000).empty(), "outside radius");
	check(one(moving.At(100000), .38f), "approach at recorded actor feet");
	check(one(moving.At(110000), .48f), "subframe actor position");
	check(one(moving.At(110000, .02f), .4904f), "live animator fractional step");
	check(one(moving.At(140000), .58f), "persistent idle stopped during hit");
	check(one(moving.At(200000), 1.f), "peak after idle restarts");
	check(moving.At(250000).empty(), "destroyed effect absent at lifetime endpoint");
	check(moving.At(299999).empty(), "destroyed effect absent afterward");
	check(one(moving.At(110000, .02f), .4904f), "seek and reverse restore same fractional factor");
	check(one(moving.At(100000), .38f), "reverse approach");
	check(one(moving.At(200000, .2f), 1.f), "step never exceeds peak");

	SFixture fixed;
	fixed.actor.x_count = 1;
	fixed.x[0].pos[0] = 6.f;
	check(fixed.At(0).empty(), "created but never played");
	check(one(fixed.At(1000), .48f), "first PLAY at its exact time");
	fixed.fx[0].ev_count = 1;
	check(fixed.At(10000).empty(), "parent without PLAY or carried clock");
	fixed.fx[0].play_us = 10001;
	check(fixed.At(10000).empty(), "future play clock");
	fixed.fx[0].play_us = -100;
	fixed.fx[0].flags = EFF_PLAYING | EFF_PARENT_XFORM;
	check(one(fixed.At(10000), .48f), "carried LIVE with parent and play clock");
	fixed.fx[0].flags = EFF_STOPPING | EFF_PARENT_XFORM;
	check(one(fixed.At(10000), .48f), "carried stopped idle through hit");
	fixed.fx[0].t0_us = 10001;
	check(fixed.At(10000).empty(), "FX before life");
	fixed.fx[0].t0_us = 0;
	fixed.events[0].arg = 2;
	check(fixed.At(10000).empty(), "invalid parent index");
	fixed.events[0].arg = 0;
	fixed.events[0].t_us = 10001;
	check(fixed.At(10000).empty(), "parent only in future");
	fixed.events[0].t_us = 0;

	fixed.actor.flags = 0;
	check(fixed.At(10000).empty(), "ordinary puppet excluded");
	fixed.actor.flags = PUF_ACTOR;
	fixed.actor.cls = PC_STALKER;
	check(fixed.At(10000).empty(), "actor flag alone insufficient");
	fixed.actor.cls = PC_ACTOR;
	fixed.actor.t1_us = 10000;
	check(fixed.At(10000).empty(), "actor at despawn boundary");
	fixed.actor.t1_us = 300000;
	fixed.actor.t0_us = 10001;
	check(fixed.At(10000).empty(), "actor before spawn");
	fixed.actor.t0_us = 0;
	fixed.x[0].t_us = 10001;
	check(fixed.At(10000).empty(), "actor before first sample");
	fixed.x[0].t_us = 0;

	const char* rejected[] = {"mincer", "sarcophagus", "wrong dictionary kind", "hit effect", "missing name"};
	for (uint32_t id = 2; id <= 6; ++id) {
		fixed.fx[0].effect = id;
		check(fixed.At(10000).empty(), rejected[id - 2]);
	}
	fixed.fx[0].effect = 1;
	fixed.zones[0].pos[0] = .011f;
	check(fixed.At(10000).empty(), "no matching spawn sphere");
	fixed.zones[0].pos[0] = .009f;
	check(one(fixed.At(10000), .48f), "subcentimetre stock position match");
	fixed.zones[0].pos[0] = 0.f;
	fixed.zones.push_back({{0.f, 2.f, 3.f}, 8.f});
	check(fixed.At(10000).empty(), "ambiguous stock radius");
	fixed.zones.pop_back();
	fixed.zones.push_back({{0.f, 2.f, 3.f}, 4.f});
	check(one(fixed.At(10000), .48f), "same stock radius repeated");
	fixed.zones.pop_back();

	fixed.x[0].pos[0] = 10.8f;
	check(fixed.At(10000).empty(), "exact outer boundary");
	fixed.x[0].pos[0] = 10.79f;
	check(one(fixed.At(10000), .01f), "minimum factor on entering outer boundary");
	fixed.x[0].pos[0] = .8f;
	check(one(fixed.At(10000), 1.f), "exact inner boundary");
	fixed.x[0].pos[0] = 6.f;

	fixed.iv.effects = 2;
	fixed.zones.push_back({{3.f, 2.f, 3.f}, 2.f});
	const std::vector<float> both = fixed.At(10000);
	check(both.size() == 2 && fabsf(both[0] - .48f) < .00001f && fabsf(both[1] - .48f) < .00001f,
		"overlapping Springboards contribute independently");
	fixed.fx[1].t1_us = 10000;
	check(one(fixed.At(10000), .48f), "overlap ends when a zone is destroyed");

	printf("%s, %d checks\n", failed ? "FAILED" : "all ok", checks);
	return failed ? 1 : 0;
}
