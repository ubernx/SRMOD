// Legacy radiation-zone postprocess follows the live bounding sphere and the loaded map.
// Build with the reader sources and the two compiler modes documented in srm_reader_test.cpp.
#include <float.h>
#include <stdio.h>
#include "xrGame/srm_demo/play/SrmZonePp.h"

using namespace srmd;
using namespace srmd::play;

// Stock game.graph level IDs differ from the numbers in the level names.
static const uint32_t military = 11, bar = 7;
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
		*kind = DK_PARTICLE;
		return id == 1 ? "anomaly2\\bold_idle" : nullptr;
	}
};

struct SFixture
{
	SSrmInterval iv = {};
	SSrmPuppetTrack actor = {};
	SSrmXSample x[2] = {
		{0, {0, 0, 0}, {0, 0, 0, 1}, 0},
		{20000, {0, 0, 0}, {0, 0, 0, 1}, 0},
	};
	SSrmEffectTrack fx = {1, 1, EFF_PLAYING | EFF_PARENT_XFORM, 0, 100000, -1000, 0, 1};
	SSrmEffectEvent event = {0, FX_PARENT, 0};
	SSrmParent parent = {{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, {0, 0, 0}, EPF_XFORM};
	SZoneProfile springboards, radiation;

	SFixture()
	{
		iv.t1_us = 100000;
		actor.id = 1;
		actor.cls = PC_ACTOR;
		actor.flags = PUF_ACTOR;
		actor.t1_us = iv.t1_us;
		actor.x_count = 1;
		iv.puppet = &actor; iv.puppets = 1;
		iv.x = x; iv.xs = 2;
		radiation.inner = .1f;
		radiation.outer = .9f;
		springboards.inner = .2f;
		springboards.outer = 2.7f;
	}

	void AtPosition(float a, float b, float c)
	{
		x[0].pos[0] = a; x[0].pos[1] = b; x[0].pos[2] = c;
	}

	std::vector<float> At(uint64_t t = 0, uint32_t level = military, float dt = 0.f) const
	{
		std::vector<float> out;
		ZonesAt(iv, t, dt, SDict(), level, springboards, radiation,
			[&](float f) { out.push_back(f); });
		return out;
	}
};

static bool one(const std::vector<float>& values, float f)
{
	return values.size() == 1 && fabsf(values[0] - f) < .00001f;
}

static bool two(const std::vector<float>& values, float a, float b)
{
	return values.size() == 2 &&
		((fabsf(values[0] - a) < .00001f && fabsf(values[1] - b) < .00001f) ||
		(fabsf(values[1] - a) < .00001f && fabsf(values[0] - b) < .00001f));
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	SFixture real;
	// Exact stock mil_zone_radioactive_average_0002 (graph vertex 1729): a box
	// with axes of 115.917 m, 9.370 m and 18.046 m. The 30 m z offset is beyond
	// the rotated box and remains inside the engine's proximity sphere.
	const SZoneSpawn box = {{-228.041016f, -9.293883f, 140.397079f}, 58.843658f, military};
	real.radiation.zones.push_back(box);
	real.AtPosition(box.pos[0], box.pos[1], box.pos[2] + 30.f);
	const float factor = (.9f * box.radius - 30.f) / (.8f * box.radius);
	check(one(real.At(), factor), "stock Military box proximity outside radiation contact, with no sounds or particles");
	check(one(real.At(0, military, .02f), factor + .02f * (1.f - factor)), "stock live PP fractional animator step");
	check(real.At(0, bar).empty(), "same coordinates on l05_bar excluded");
	check(real.At(0, UINT32_MAX).empty(), "missing loaded level excludes radiation");
	real.radiation.zones[0].level = UINT32_MAX;
	check(real.At().empty(), "unmapped spawn excludes radiation");
	check(real.At(0, UINT32_MAX).empty(), "two unmapped levels cannot match");
	real.radiation.zones[0].level = military;
	real.radiation.zones.push_back({{box.pos[0], box.pos[1], box.pos[2]}, 58.843658f, bar});
	check(one(real.At(), factor), "foreign-level overlap does not double PP");

	// Recorded Military pass at 100 Hz. Even at peak brightness the actor is
	// over ten metres outside the narrow face of the contact box.
	real.AtPosition(-251.7912f, -24.4268f, 95.5114f);
	check(real.At(0, military, .01f).empty(), "Military before entry at 249.292 s");
	real.AtPosition(-251.7428f, -24.4498f, 95.5581f);
	check(one(real.At(0, military, .01f), .0199f), "Military entry at 249.297 s");
	real.AtPosition(-215.2523f, -12.2595f, 121.7318f);
	check(one(real.At(0, military, .01f), .643845f), "Military peak at 254.245 s");
	real.AtPosition(-176.4810f, -16.7265f, 149.8217f);
	check(one(real.At(0, military, .01f), .0199f), "Military still inside at 258.832 s");
	real.AtPosition(-176.4550f, -16.8088f, 149.8981f);
	check(real.At(0, military, .01f).empty(), "Military clear at 258.837 s");

	SFixture moving;
	moving.radiation.zones.push_back({{0, 0, 0}, 10.f, military});
	moving.AtPosition(10.f, 0, 0);
	check(moving.At().empty(), "outside upper radius");
	moving.AtPosition(9.f, 0, 0);
	check(moving.At().empty(), "exact upper radius excluded");
	moving.AtPosition(8.99f, 0, 0);
	check(one(moving.At(), .01f), "minimum nonzero factor on entering");
	moving.AtPosition(5.f, 0, 0);
	check(one(moving.At(), .5f), "halfway proximity");
	check(one(moving.At(0, military, .02f), .51f), "fractional stepping");
	moving.AtPosition(1.f, 0, 0);
	check(one(moving.At(), 1.f), "exact inner radius full peak");
	moving.AtPosition(0.f, 0, 0);
	check(one(moving.At(), 1.f), "inside inner radius full peak");

	moving.actor.x_count = 2;
	moving.AtPosition(10.f, 0, 0);
	moving.x[1].pos[0] = 0;
	check(moving.At().empty(), "start outside");
	check(one(moving.At(10000), .5f), "interpolated actor feet");
	check(one(moving.At(20000), 1.f), "arriving at zone centre");
	check(one(moving.At(10000, military, .02f), .51f), "reverse and shutter seek sampling");
	check(moving.At().empty(), "seek outside clears effect");
	check(one(moving.At(20000), 1.f), "seek inside restores effect");
	moving.actor.flags = 0;
	check(moving.At(20000).empty(), "unflagged puppet excluded");
	moving.actor.flags = PUF_ACTOR;
	moving.actor.cls = PC_STALKER;
	check(moving.At(20000).empty(), "actor flag cannot substitute for actor class");
	moving.actor.cls = PC_ACTOR;
	moving.actor.t1_us = 20000;
	check(moving.At(20000).empty(), "actor lifetime respected");

	SFixture overlap;
	overlap.AtPosition(5.f, 0, 0);
	overlap.radiation.zones.push_back({{0, 0, 0}, 10.f, military});
	overlap.radiation.zones.push_back({{3, 0, 0}, 10.f, military});
	check(two(overlap.At(), .5f, .875f), "overlapping radiation zones contribute independently");
	overlap.radiation.zones.pop_back();
	overlap.springboards.zones.push_back({{0, 0, 0}, 4.f});
	overlap.springboards.range2 = SpringboardRange2(overlap.springboards.zones, overlap.springboards.outer);
	check(one(overlap.At(), .5f), "Springboard still requires recorded idle particle");
	overlap.iv.effect = &overlap.fx; overlap.iv.effects = 1;
	overlap.iv.effect_event = &overlap.event; overlap.iv.effect_events = 1;
	overlap.iv.parent = &overlap.parent; overlap.iv.parents = 1;
	check(two(overlap.At(), .5f, .58f), "radiation and Springboard contribute simultaneously");
	overlap.radiation.zones.clear();
	check(one(overlap.At(), .58f), "Springboard works with no radiation zones");

	printf("%s, %d checks\n", failed ? "FAILED" : "all ok", checks);
	return failed ? 1 : 0;
}
