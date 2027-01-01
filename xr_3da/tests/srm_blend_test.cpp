// Standalone test of srm_demo/format/SrmBlend.h, the blend clock rule of the design, E.6a (not part of any vcxproj). Both
// variants, from Git Bash at the root of the repository:
//
//   F="../srm_demo/format/SrmCodec.cpp ../srm_demo/format/SrmRecordsWorld.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_blend_test /O2 $F"
//   SRM_TEST_OUT=srm_blend_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_blend_test /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24 $F"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "srm_demo/format/SrmRecordsWorld.h"

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok) {
		++g_fail;
		if (g_fail <= 50) printf("FAIL: %s\n", what.c_str());
	}
}

static uint32_t g_rng = 0x2545F491u;
static uint32_t next_u32()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}
static uint32_t below(uint32_t n) { return next_u32() % n; }
static float between(float low, float high) { return low + (high - low) * (float)below(10001) / 10000.f; }

// ---------------------------------------------------------------------------------------------
// The engine: CKinematicsAnimated::UpdateTracks of SkeletonAnimated.cpp, copied by hand with its loops, its lists of
// pointers and its way to erase. Keep it as the engine has it; it is what AdvanceBlend is measured against.
// ---------------------------------------------------------------------------------------------

struct CBlend
{
	enum ECurvature { eFREE_SLOT = 0, eFixed, eAccrue, eFalloff };
	float blendAmount, timeCurrent, timeTotal;
	uint32_t motionID;
	uint16_t bone_or_part;
	ECurvature blend;
	float blendAccrue, blendFalloff, blendPower, speed;
	bool playing, stop_at_end;
};

struct CEngine
{
	CBlend pool[64];
	std::vector<CBlend*> blend_cycles[4], blend_fx;
	uint32_t Update_LastTime;

	CEngine() : Update_LastTime(0) { memset(pool, 0, sizeof(pool)); }

	void UpdateTracks(uint32_t dwTimeGlobal)
	{
		const float SAMPLE_SPF = 1.f / 30.f;
		if (Update_LastTime == dwTimeGlobal) return;
		uint32_t DT = dwTimeGlobal - Update_LastTime;
		if (DT > 66) DT = 66;
		float dt = float(DT) / 1000.f;
		Update_LastTime = dwTimeGlobal;
		for (int part = 0; part < 4; part++) {
			for (size_t I = 0; I < blend_cycles[part].size(); I++) {
				CBlend& B = *blend_cycles[part][I];
				if (B.playing) {
					B.timeCurrent += dt * B.speed;
				}
				switch (B.blend) {
				case CBlend::eFixed:
					B.blendAmount += dt * B.blendAccrue * B.blendPower;
					if (B.blendAmount > B.blendPower) B.blendAmount = B.blendPower;
					if (B.stop_at_end && (B.timeCurrent > (B.timeTotal - SAMPLE_SPF))) {
						B.timeCurrent = B.timeTotal - SAMPLE_SPF;
						B.playing = false;
					}
					break;
				case CBlend::eAccrue:
					B.blendAmount += dt * B.blendAccrue * B.blendPower;
					if (B.stop_at_end && (B.timeCurrent > (B.timeTotal - SAMPLE_SPF))) {
						B.timeCurrent = B.timeTotal - SAMPLE_SPF;
						B.playing = false;
						B.blend = CBlend::eFixed;
					}
					if (B.blendAmount >= B.blendPower) {
						B.blendAmount = B.blendPower;
						B.blend = CBlend::eFixed;
					}
					break;
				case CBlend::eFalloff:
					B.blendAmount -= dt * B.blendFalloff * B.blendPower;
					if (B.blendAmount <= 0) {
						B.blend = CBlend::eFREE_SLOT;
						blend_cycles[part].erase(blend_cycles[part].begin() + I);
						I--;
					}
					break;
				default:
					break;
				}
			}
		}
		for (size_t I = 0; I < blend_fx.size(); I++) {
			CBlend& B = *blend_fx[I];
			if (!B.playing) continue;
			B.timeCurrent += dt * B.speed;
			switch (B.blend) {
			case CBlend::eFixed:
				B.blend = CBlend::eFalloff;
				break;
			case CBlend::eAccrue:
				B.blendAmount += dt * B.blendAccrue * B.blendPower * B.speed;
				if (B.blendAmount >= B.blendPower) {
					B.blendAmount = B.blendPower;
					B.blend = CBlend::eFixed;
				}
				break;
			case CBlend::eFalloff:
				B.blendAmount -= dt * B.blendFalloff * B.blendPower * B.speed;
				if (B.blendAmount <= 0) {
					B.blend = CBlend::eFREE_SLOT;
					blend_fx.erase(blend_fx.begin() + I);
					I--;
				}
				break;
			default:
				break;
			}
		}
	}

	// What the capture does: every live blend with its slot, cycles first.
	std::vector<SBlendState> Capture() const
	{
		std::vector<SBlendState> out;
		for (int part = 0; part < 4; part++)
			for (const CBlend* b : blend_cycles[part]) out.push_back(One(*b, BLK_CYCLE));
		for (const CBlend* b : blend_fx) out.push_back(One(*b, BLK_FX));
		return out;
	}
	SBlendState One(const CBlend& b, uint8_t kind) const
	{
		const SBlendState s = { (uint8_t)(&b - pool), b.motionID, kind, b.bone_or_part, (uint8_t)b.blend,
			(uint8_t)((b.playing ? BLF_PLAYING : 0) | (b.stop_at_end ? BLF_STOP_AT_END : 0)), b.blendAmount, b.blendPower,
			b.blendAccrue, b.blendFalloff, b.timeCurrent, b.timeTotal, b.speed };
		return s;
	}
	CBlend* Free()
	{
		for (CBlend& b : pool)
			if (b.blend == CBlend::eFREE_SLOT) return &b;
		return nullptr;
	}
	// PlayCycle and PlayFX: the old cycles of the part fall off, a new blend accrues.
	void Play(bool fx)
	{
		const uint32_t part = below(4);
		std::vector<CBlend*>& list = fx ? blend_fx : blend_cycles[part];
		CBlend* b = Free();
		if (!b || list.size() >= 16) return;
		if (!fx)
			for (CBlend* old : list) {
				old->blend = CBlend::eFalloff;
				old->blendFalloff = between(1.f, 20.f);
			}
		b->blend = CBlend::eAccrue;
		b->blendAmount = 0.00001f;
		b->blendAccrue = between(1.f, 20.f);
		b->blendFalloff = between(1.f, 20.f);
		b->blendPower = fx ? between(0.2f, 1.f) : 1.f;
		b->speed = between(0.5f, 2.f);
		b->motionID = next_u32() & 0xFFFF;
		b->timeCurrent = 0.f;
		b->timeTotal = between(0.1f, 4.f);
		b->bone_or_part = (uint16_t)(fx ? below(64) : part);
		b->playing = true;
		b->stop_at_end = !fx && below(2);
		list.push_back(b);
	}
};

static bool Same(const SBlendState& a, const SBlendState& b)
{
	return a.slot == b.slot && a.motion == b.motion && a.kind == b.kind && a.bone_or_part == b.bone_or_part && a.state == b.state &&
		a.flags == b.flags && a.power == b.power && a.accrue == b.accrue && a.falloff == b.falloff && a.time_total == b.time_total &&
		a.speed == b.speed;
}
static bool Close(const SBlendState& a, const SBlendState& b, float time, float amount)
{
	return Same(a, b) && fabsf(a.time_current - b.time_current) <= time && fabsf(a.amount - b.amount) <= amount;
}
static std::string Text(const SBlendState& b)
{
	char t[200];
	snprintf(t, sizeof(t), "slot %u kind %u state %u flags %u amount %g/%g time %g/%g speed %g", b.slot, b.kind, b.state, b.flags,
		b.amount, b.power, b.time_current, b.time_total, b.speed);
	return t;
}

// ---------------------------------------------------------------------------------------------
// One blend
// ---------------------------------------------------------------------------------------------

static SBlendState Blend(uint8_t kind, uint8_t state, uint8_t flags)
{
	const SBlendState b = { 5, 77, kind, 2, state, flags, 0.25f, 0.5f, 4.f, 2.f, 1.f, 2.f, 1.5f };
	return b;
}

static void TestHand()
{
	// Values worked out by hand. dt is 1/16 s.
	const int64_t dt = 62500;
	struct { const char* what; SBlendState b; uint8_t state, flags; float amount, time; bool ended; } cases[] = {
		{ "cycle accrue", Blend(BLK_CYCLE, BLC_ACCRUE, 1), BLC_ACCRUE, 1, 0.375f, 1.09375f, false },
		{ "cycle accrue, not playing", Blend(BLK_CYCLE, BLC_ACCRUE, 0), BLC_ACCRUE, 0, 0.375f, 1.f, false },
		{ "cycle fixed", Blend(BLK_CYCLE, BLC_FIXED, 1), BLC_FIXED, 1, 0.375f, 1.09375f, false },
		{ "cycle falloff", Blend(BLK_CYCLE, BLC_FALLOFF, 1), BLC_FALLOFF, 1, 0.1875f, 1.09375f, false },
		{ "fx accrue", Blend(BLK_FX, BLC_ACCRUE, 1), BLC_ACCRUE, 1, 0.4375f, 1.09375f, false },
		{ "fx fixed", Blend(BLK_FX, BLC_FIXED, 1), BLC_FALLOFF, 1, 0.25f, 1.09375f, false },
		{ "fx falloff", Blend(BLK_FX, BLC_FALLOFF, 1), BLC_FALLOFF, 1, 0.15625f, 1.09375f, false },
		{ "fx not playing", Blend(BLK_FX, BLC_FALLOFF, 0), BLC_FALLOFF, 0, 0.25f, 1.f, false },
		{ "cycle of an unknown state", Blend(BLK_CYCLE, 9, 1), 9, 1, 0.25f, 1.09375f, false } };
	for (auto& c : cases) {
		SBlendState b = c.b;
		bool ended = true;
		AdvanceBlend(b, dt, ended);
		check(b.state == c.state && b.flags == c.flags && fabsf(b.amount - c.amount) < 1e-6f && fabsf(b.time_current - c.time) < 1e-6f &&
			ended == c.ended, std::string("by hand: ") + c.what + ": " + Text(b));
		SBlendState z = c.b;
		AdvanceBlend(z, 0, ended);
		check(!ended && !memcmp(&z, &c.b, sizeof(z)), std::string("no time: ") + c.what);
		AdvanceBlend(z, -1000, ended);
		check(!ended && !memcmp(&z, &c.b, sizeof(z)), std::string("time backwards: ") + c.what);
	}
	bool ended;
	SBlendState b = Blend(BLK_CYCLE, BLC_ACCRUE, 1);
	AdvanceBlend(b, 125000, ended);
	check(b.state == BLC_FIXED && b.amount == 0.5f && !ended, "accrue reaches its power");
	b = Blend(BLK_CYCLE, BLC_FALLOFF, 1);
	AdvanceBlend(b, 250000, ended);
	check(ended && b.state == BLC_FREE, "falloff ends at 0");
	b = Blend(BLK_CYCLE, BLC_ACCRUE, 3);
	b.time_current = 1.9f;
	AdvanceBlend(b, dt, ended);
	check(b.state == BLC_FIXED && b.flags == BLF_STOP_AT_END && fabsf(b.time_current - (2.f - 1.f / 30.f)) < 1e-6f &&
		fabsf(b.amount - 0.375f) < 1e-6f, "stop at end while accruing");
	b = Blend(BLK_CYCLE, BLC_FALLOFF, 3);
	b.time_current = 1.99f;
	AdvanceBlend(b, dt, ended);
	check(b.flags == 3 && b.time_current > 2.f, "a blend that falls off does not stop at its end");

	// No limit in AdvanceBlend, 66 ms in AdvanceBlends.
	b = Blend(BLK_CYCLE, BLC_FIXED, 1);
	b.time_total = 100.f;
	SBlendState list[3] = { b, Blend(BLK_CYCLE, BLC_FALLOFF, 1), b };
	list[1].amount = 0.01f;
	list[2].slot = 9;
	AdvanceBlend(b, 10000000, ended);
	check(fabsf(b.time_current - 16.f) < 1e-4f, "10 s in one step");
	int n = 3;
	AdvanceBlends(list, n, 10000000);
	check(n == 2 && list[0].slot == 5 && list[1].slot == 9 && fabsf(list[0].time_current - 1.099f) < 1e-5f, "66 ms, ended ones leave");
	SBlendState same[2] = { list[0], list[1] };
	AdvanceBlends(list, n, 0);
	check(n == 2 && !memcmp(same, list, sizeof(same)), "no gap");
	AdvanceBlends(list, n, INT64_MIN);
	check(n == 2 && !memcmp(same, list, sizeof(same)), "gap backwards");
	n = 0;
	AdvanceBlends(nullptr, n, 1000);
	check(n == 0, "no blends");
}

// All combinations of state, kind and flags with random values: the engine and AdvanceBlends in steps of 1 ms side by side.
static void TestSteps()
{
	float worst_time = 0.f, worst_amount = 0.f;
	int ends = 0;
	for (int round = 0; round < 4000; ++round) {
		CEngine e;
		const int kind = round & 1, state = 1 + round / 2 % 3, flags = round / 6 % 4;
		CBlend& b = e.pool[round % 64];
		b.blend = (CBlend::ECurvature)state;
		b.blendPower = between(0.1f, 1.f);
		b.blendAmount = b.blendPower * between(0.f, 1.f);
		b.blendAccrue = between(0.f, 20.f);
		b.blendFalloff = between(0.f, 20.f);
		b.timeTotal = between(0.1f, 3.f);
		b.timeCurrent = b.timeTotal * between(0.f, 1.f);
		b.speed = below(10) ? between(0.1f, 3.f) : between(-2.f, 0.f);
		b.playing = (flags & BLF_PLAYING) != 0;
		b.stop_at_end = (flags & BLF_STOP_AT_END) != 0;
		b.motionID = 7;
		b.bone_or_part = (uint16_t)(kind ? 40 : round % 4);
		(kind ? e.blend_fx : e.blend_cycles[b.bone_or_part]).push_back(&b);

		std::vector<SBlendState> mine = e.Capture();
		int n = 1;
		for (int ms = 1; ms <= 400; ++ms) {
			e.UpdateTracks((uint32_t)ms);
			AdvanceBlends(mine.data(), n, 1000);
			const std::vector<SBlendState> live = e.Capture();
			if ((int)live.size() != n) { check(false, "1 ms steps: end at another step, round " + std::to_string(round)); break; }
			if (!n) { ++ends; break; }
			if (!Close(live[0], mine[0], 0.00005f, 0.00005f)) {
				check(false, "1 ms steps: " + Text(live[0]) + " != " + Text(mine[0]));
				break;
			}
			worst_time = fmaxf(worst_time, fabsf(live[0].time_current - mine[0].time_current));
			worst_amount = fmaxf(worst_amount, fabsf(live[0].amount - mine[0].amount));
		}
		++g_checks;
	}
	printf("1 ms steps: %d blends ended, worst difference %g s, amount %g\n", ends, worst_time, worst_amount);
	check(ends > 300, "1 ms steps: blends end");

	// One large step is the sum of the small ones, as long as the curve does not change.
	for (int round = 0; round < 2000; ++round) {
		SBlendState b = Blend((uint8_t)(round & 1), (uint8_t)(round & 2 ? BLC_ACCRUE : BLC_FALLOFF), 1);
		b.accrue = between(0.f, 3.f);
		b.falloff = between(0.f, 3.f);
		b.speed = between(0.1f, 2.f);
		SBlendState big = b;
		const int ms = 1 + (int)below(66);
		bool ended;
		for (int i = 0; i < ms; ++i) AdvanceBlend(b, 1000, ended);
		AdvanceBlend(big, ms * 1000, ended);
		check(Close(b, big, 0.00005f, 0.00005f), "one step: " + Text(b) + " != " + Text(big));
	}
}

// Whole models with a life: motions start and end, updates come after random gaps.
static void TestModel()
{
	for (int round = 0; round < 40; ++round) {
		CEngine e;
		e.Update_LastTime = round & 1 ? 0xFFFFFF00u : 1000;		// the engine's clock may wrap
		std::vector<SBlendState> mine;
		uint32_t now = e.Update_LastTime;
		bool ok = true;
		for (int i = 0; i < 400 && ok; ++i) {
			if (below(4) == 0) {
				e.Play(below(2) != 0);
				mine = e.Capture();
			}
			const uint32_t gap = below(8) ? below(40) : below(600);
			now += gap;
			e.UpdateTracks(now);
			int n = (int)mine.size();
			AdvanceBlends(mine.data(), n, (int64_t)gap * 1000);
			mine.resize(n);
			const std::vector<SBlendState> live = e.Capture();
			ok = live.size() == mine.size();
			for (size_t k = 0; k < live.size() && ok; ++k) ok = Close(live[k], mine[k], 0.0001f, 0.0001f);
			// Rounding may let a blend end one update apart after a long time: start again from the engine.
			mine = live;
		}
		check(ok, "model with random gaps, round " + std::to_string(round));
	}
}

// ---------------------------------------------------------------------------------------------
// Recorder and reader (the rules of E.6a), through the records
// ---------------------------------------------------------------------------------------------

struct SState { int64_t u_us; std::vector<SBlendState> list; };

static int Find(const std::vector<SBlendState>& list, uint8_t slot)
{
	for (size_t i = 0; i < list.size(); ++i)
		if (list[i].slot == slot) return (int)i;
	return -1;
}

static void Step(std::vector<SBlendState>& list, int64_t gap_us)
{
	int n = (int)list.size();
	AdvanceBlends(list.data(), n, gap_us);
	list.resize(n);
}

struct SRecorder
{
	std::vector<SBlendState> mirror;
	int64_t u_ms;
	int blends, ticks, clocks;

	SRecorder() : u_ms(0), blends(0), ticks(0), clocks(0) {}

	// One sample: 'live' is the engine's list at U. Gives the body and its record type.
	std::vector<uint8_t> Sample(const std::vector<SBlendState>& live, int64_t u, int32_t age, uint8_t& type)
	{
		Step(mirror, (u - u_ms) * 1000);
		u_ms = u;
		bool same = live.size() == mirror.size(), near_ = true;
		for (const SBlendState& m : mirror) {
			const int k = same ? Find(live, m.slot) : -1;
			same = k >= 0 && Same(live[k], m);
			if (!same) break;
			near_ = near_ && Close(live[k], m, 0.0005f, 0.002f);
		}
		std::vector<uint8_t> out(4000);
		size_t n;
		if (!same) {
			mirror = live;
			const SWorldBlends v = { 1, { age, 0, (uint8_t)live.size(), live.data() } };
			n = Encode(v, out.data(), out.size());
			type = WORLD_BLENDS;
			++blends;
		}
		else {
			std::vector<SBlendClock> clock;
			if (!near_) {
				for (SBlendState& m : mirror) {
					const SBlendState& l = live[Find(live, m.slot)];
					m.time_current = l.time_current;
					m.amount = l.amount;
					clock.push_back(SBlendClock{ m.time_current, m.amount });
				}
				++clocks;
			}
			const SWorldTick v = { 1, { age, (uint8_t)(near_ ? 0 : BLL_CLOCKS), (uint8_t)clock.size(), clock.data() } };
			n = Encode(v, out.data(), out.size());
			type = WORLD_TICK;
			++ticks;
		}
		check(n != 0, "recorder: record is written");
		out.resize(n);
		return out;
	}
};

static bool Read(SState& s, uint8_t type, const std::vector<uint8_t>& body, int64_t now_ms)
{
	if (type == WORLD_BLENDS) {
		SWorldBlendsView v;
		if (!Decode(body.data(), body.size(), v)) return false;
		s.u_us = (now_ms - v.blends.age_ms) * 1000;
		s.list.resize(v.blends.count);
		for (uint32_t i = 0; i < v.blends.count; ++i) Item(v.blends, i, s.list[i]);
		return true;
	}
	SWorldTickView v;
	if (!Decode(body.data(), body.size(), v)) return false;
	const int64_t u = (now_ms - v.tick.age_ms) * 1000;
	Step(s.list, u - s.u_us);
	s.u_us = u;
	if (!(v.tick.flags & BLL_CLOCKS)) return true;
	if (v.tick.count != s.list.size()) return false;
	for (uint32_t i = 0; i < v.tick.count; ++i) {
		SBlendClock c;
		Item(v.tick, i, c);
		s.list[i].time_current = c.time_current;
		s.list[i].amount = c.amount;
	}
	return true;
}

static bool EqualLists(const std::vector<SBlendState>& a, const std::vector<SBlendState>& b)
{
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (!Same(a[i], b[i]) || FloatBits(a[i].time_current) != FloatBits(b[i].time_current) ||
			FloatBits(a[i].amount) != FloatBits(b[i].amount)) return false;
	return true;
}

static void TestRecorder()
{
	int blends = 0, ticks = 0, clocks = 0, meets = 0, linear = 0, stepped = 0, gone = 0;
	for (int round = 0; round < 60; ++round) {
		CEngine e;
		SRecorder rec;
		SState reader = { 0, {} };
		std::vector<SState> states;
		int64_t now = 0;
		for (int i = 0; i < 500; ++i) {
			// Between two samples the engine updates the model a few times, or once after a long gap.
			const uint32_t updates = 1 + below(5);
			for (uint32_t k = 0; k < updates; ++k) {
				now += below(10) ? 1 + below(20) : 60 + below(500);
				e.UpdateTracks((uint32_t)now);
				if (below(40) == 0) {
					const uint32_t count = 1 + below(3);
					for (uint32_t p = 0; p < count; ++p) e.Play(below(3) == 0);
				}
			}
			const int32_t age = (int32_t)below(3) * (int32_t)below(50);
			now += age;					// the sample comes later than the last update
			uint8_t type = 0;
			const std::vector<SBlendState> live = e.Capture();
			const std::vector<uint8_t> body = rec.Sample(live, now - age, age, type);
			if (!Read(reader, type, body, now)) { check(false, "reader: record is refused"); return; }
			if (!EqualLists(reader.list, rec.mirror) || reader.u_us != (now - age) * 1000) { check(false, "reader equals the mirror"); return; }
			bool ok = live.size() == reader.list.size();
			for (const SBlendState& r : reader.list) {
				const int k = Find(live, r.slot);
				ok = ok && k >= 0 && Close(live[k], r, 0.00051f, 0.0021f);
			}
			if (!ok) { check(false, "reader is within the tolerances of the game"); return; }
			states.push_back(reader);
		}
		blends += rec.blends;
		ticks += rec.ticks;
		clocks += rec.clocks;

		// Between the records.
		for (size_t i = 0; i + 1 < states.size(); ++i) {
			const SState &a = states[i], &b = states[i + 1];
			const int64_t gap = b.u_us - a.u_us;
			for (const SBlendState& x : a.list) {
				const int k = Find(b.list, x.slot);
				const SBlendState* next = k >= 0 ? &b.list[k] : nullptr;
				SBlendState out;
				BlendBetween(x, next, 0, gap, out);
				if (!EqualLists({ out }, { x })) { check(false, "BlendBetween: meets the record before"); return; }
				const bool same = next && next->motion == x.motion && next->kind == x.kind && next->bone_or_part == x.bone_or_part &&
					next->time_current >= x.time_current;
				if (same) {
					BlendBetween(x, next, gap, gap, out);
					if (FloatBits(out.time_current) != FloatBits(next->time_current) || FloatBits(out.amount) != FloatBits(next->amount)) {
						check(false, "BlendBetween: meets the record behind");
						return;
					}
					++meets;
					float last = x.time_current;
					for (int q = 1; q < 8; ++q) {
						BlendBetween(x, next, gap * q / 8, gap, out);
						const float f = (float)q / 8.f, want = x.time_current + (next->time_current - x.time_current) * f;
						if (out.time_current < last || out.time_current > next->time_current + 1e-5f || fabsf(out.time_current - want) > 1e-3f) {
							check(false, "BlendBetween: straight and never backwards");
							return;
						}
						last = out.time_current;
					}
					++linear;
				}
				else {
					const int64_t since = below((uint32_t)gap);
					BlendBetween(x, next, since, gap, out);
					SBlendState want = x;
					bool ended;
					AdvanceBlend(want, since < 66000 ? since : 66000, ended);
					if (!EqualLists({ out }, { want }) || ended != (out.state == BLC_FREE)) { check(false, "BlendBetween: stepped"); return; }
					++stepped;
					gone += ended;
				}
			}
		}
	}
	printf("recorder: %d BLENDS, %d TICK, %d of them with clocks; between: %d linear, %d stepped, %d ended\n", blends, ticks, clocks,
		linear, stepped, gone);
	check(blends > 1000 && ticks > 1000 && clocks > 100 && meets > 1000 && stepped > 100 && gone > 10, "recorder: all ways are used");
}

static void TestBetween()
{
	SBlendState a = Blend(BLK_CYCLE, BLC_FIXED, 1), b = a, out;
	b.time_current = 2.f;
	b.amount = 0.5f;
	BlendBetween(a, &b, 250000, 1000000, out);
	check(out.time_current == 1.25f && out.amount == 0.3125f && Same(out, a), "between: a quarter");
	BlendBetween(a, &b, 2000000, 1000000, out);
	check(out.time_current == 2.f && out.amount == 0.5f, "between: behind the record");
	BlendBetween(a, &b, -5, 1000000, out);
	check(out.time_current == 1.f && out.amount == 0.25f, "between: before the record");
	BlendBetween(a, &b, 0, 0, out);
	check(out.time_current == 2.f, "between: two records at one time");
	const int64_t hours = 36000000000ll;
	BlendBetween(a, &b, hours / 2, hours, out);
	check(fabsf(out.time_current - 1.5f) < 1e-6f, "between: ten hours");

	// Another blend in the slot, or one that started again: stepped, at most 66 ms.
	SBlendState other[5] = { b, b, b, b, b };
	other[0].motion = 1;
	other[1].kind = BLK_FX;
	other[2].bone_or_part = 3;
	other[3].slot = 6;
	other[4].time_current = 0.999f;
	for (int i = 0; i < 6; ++i) {
		BlendBetween(a, i < 5 ? &other[i] : nullptr, 10000000, 20000000, out);
		check(fabsf(out.time_current - 1.099f) < 1e-5f, "between: another blend " + std::to_string(i));
		BlendBetween(a, i < 5 ? &other[i] : nullptr, 10000, 20000000, out);
		check(fabsf(out.time_current - 1.015f) < 1e-5f, "between: another blend, 10 ms " + std::to_string(i));
	}
	SBlendState f = Blend(BLK_CYCLE, BLC_FALLOFF, 1);
	f.amount = 0.01f;
	BlendBetween(f, nullptr, 30000, 60000, out);
	check(out.state == BLC_FREE, "between: ended");

	// The result may be written over an input.
	SBlendState x = a;
	BlendBetween(x, &b, 250000, 1000000, x);
	check(x.time_current == 1.25f && x.amount == 0.3125f, "between: in place of the first");
	x = b;
	BlendBetween(a, &x, 250000, 1000000, x);
	check(x.time_current == 1.25f && x.amount == 0.3125f, "between: in place of the second");
}

// The blends between two records as the player shows them: those that begin or are closed in the gap (fix 1).
static void TestAppear()
{
	const int64_t gap = 40000;
	SBlendState out[8];
	SBlendState old = Blend(BLK_CYCLE, BLC_FIXED, 1);
	old.slot = 1; old.motion = 10; old.amount = old.power = 1.f; old.speed = 1.f;
	old.time_current = 2.f; old.time_total = 9.f; old.accrue = old.falloff = 5.f;
	const auto at = [&](const SBlendState* a, int na, const SBlendState* b, int nb, int64_t since) {
		return BlendsBetween(a, na, b, nb, since, gap, out, 8);
	};

	// Mixed in: began 20 ms before the record, 5 per s, so it has 0.1 there.
	SBlendState in = old;
	in.slot = 2; in.motion = 20; in.state = BLC_ACCRUE; in.amount = 0.1f; in.time_current = 0.02f;
	SBlendState two[2] = { old, in };
	two[0].state = BLC_FALLOFF; two[0].amount = 0.9f; two[0].time_current = 2.04f;
	check(at(&old, 1, two, 2, 19000) == 1, "appear: mixed in, 1 ms before its start");
	check(at(&old, 1, two, 2, 30000) == 2 && out[1].slot == 2 && fabsf(out[1].amount - 0.05f) < 1e-4f &&
		fabsf(out[1].time_current - 0.01f) < 1e-5f, "appear: mixed in, half of its share");
	// The clock was synchronised: the amount alone tells the start.
	two[1].time_current = 3.f;
	check(at(&old, 1, two, 2, 19000) == 1 && at(&old, 1, two, 2, 30000) == 2 &&
		fabsf(out[1].time_current - 2.99f) < 1e-4f, "appear: synchronised clock");
	// fx: the amount goes with the speed too, power above 1.
	SBlendState fx = in;
	fx.kind = BLK_FX; fx.power = 3.8f; fx.speed = 2.f; fx.accrue = 5.f; fx.amount = 0.76f; fx.time_current = 0.04f;
	check(at(nullptr, 0, &fx, 1, 19000) == 0 && at(nullptr, 0, &fx, 1, 30000) == 1 &&
		fabsf(out[0].amount - 0.38f) < 1e-3f, "appear: fx");

	// Started without mixing 20 ms before the record: the old cycle of its part ends there, others do not.
	SBlendState cut = in;
	cut.state = BLC_FIXED; cut.amount = cut.power = 1.f;
	SBlendState olds[2] = { old, old };
	olds[1].slot = 3; olds[1].bone_or_part = (uint16_t)(old.bone_or_part + 1);
	check(at(olds, 2, &cut, 1, 19000) == 2 && out[0].slot == 1 && out[1].slot == 3, "closed: the old one before the start");
	check(at(olds, 2, &cut, 1, 21000) == 2 && out[0].slot == 3 && out[1].slot == 2 && out[1].amount == 1.f &&
		fabsf(out[1].time_current - 0.001f) < 1e-5f, "closed: the new one from its start on");
	// The same slot again, its clock ran back.
	SBlendState again = cut;
	again.slot = old.slot; again.motion = old.motion;
	check(at(&old, 1, &again, 1, 19000) == 1 && fabsf(out[0].time_current - 2.019f) < 1e-4f, "closed: same slot, before");
	check(at(&old, 1, &again, 1, 21000) == 1 && fabsf(out[0].time_current - 0.001f) < 1e-5f, "closed: same slot, after");
	// No start inside the gap can be told: from the record on, the old one until then.
	SBlendState late = cut;
	late.time_current = 0.5f;
	check(at(&old, 1, &late, 1, gap - 1) == 1 && out[0].slot == 1, "not told: clock longer than the gap");
	late = cut; late.flags = 0;
	check(at(&old, 1, &late, 1, gap - 1) == 1 && out[0].slot == 1, "not told: it does not play");
	late = cut; late.speed = 0.f;
	check(at(&old, 1, &late, 1, gap - 1) == 1 && out[0].slot == 1, "not told: no speed");
	// Closed without a new cycle: stepped up to the record; one that falls off ends by its own step.
	check(at(&old, 1, nullptr, 0, gap - 1) == 1, "closed: nothing new");
	// A mixed start does not close anything.
	check(at(&old, 1, &in, 1, 30000) == 2, "closed: a mixed start closes nothing");
	// The place in 'out' is the limit.
	SBlendState many[8];
	for (int i = 0; i < 8; ++i) { many[i] = old; many[i].slot = (uint8_t)(10 + i); }
	check(BlendsBetween(many, 8, &cut, 1, 5000, gap, out, 3) == 3, "appear: no more than asked for");
}

// The game sets the clock of a running torso cycle to that of the legs (CStalkerAnimationPair::synchronize): it stays one
// blend, whose share goes on. Numbers of a take with the fault, the records around 7111 ms.
static void TestClockSet()
{
	const int64_t gap = 38000;
	SBlendState out[8];
	const auto cycle = [](uint8_t slot, uint32_t motion, uint16_t part, uint8_t state, float amount, float time) {
		SBlendState b = Blend(BLK_CYCLE, state, 1);
		b.slot = slot; b.motion = motion; b.bone_or_part = part; b.amount = amount; b.time_current = time;
		b.power = b.speed = 1.f; b.accrue = b.falloff = 3.f; b.time_total = 1.667f;
		return b;
	};
	const auto near_to = [](float a, float b) { return fabsf(a - b) < 1.5e-4f; };
	const SBlendState a[2] = { cycle(5, 0x5ae, 0, BLC_ACCRUE, 0.1499f, 0.05f), cycle(0, 0x4cc, 1, BLC_ACCRUE, 0.6626f, 0.2209f) };
	SBlendState b[3] = { cycle(5, 0x5ae, 0, BLC_FALLOFF, 0.1380f, 0.088f), cycle(6, 0x4a3, 0, BLC_ACCRUE, 0.f, 0.f),
		cycle(0, 0x4cc, 1, BLC_ACCRUE, 0.7766f, 0.f) };
	const auto at = [&](int64_t since) { return BlendsBetween(a, 2, b, 3, since, gap, out, 8); };
	check(at(16331) == 2 && out[1].slot == 0 && near_to(out[1].time_current, 0.2209f + 0.016331f) && near_to(out[1].amount, 0.7116f),
		"clock set at the record: one blend, its old clock runs on");
	check(at(gap - 1) == 2 && near_to(out[1].time_current, 0.2589f) && near_to(out[1].amount, 0.7766f), "clock set at the record: up to the record");

	// The legs began 10 ms before the record: both have their clock from there on.
	b[1].amount = 0.03f; b[1].time_current = b[2].time_current = 0.01f;
	check(at(27000) == 2 && near_to(out[1].time_current, 0.2479f), "clock set in the gap: before");
	check(at(33000) == 3 && out[1].slot == 0 && near_to(out[1].time_current, 0.005f) && near_to(out[1].amount, 0.7616f) && out[2].slot == 6,
		"clock set in the gap: after, one blend");
	// The legs took up the place of the cycle before, so their clock is longer than the gap: their share tells the start.
	b[1].time_current = b[2].time_current = 0.1f;
	check(at(27000) == 2 && near_to(out[1].time_current, 0.2479f), "clock of synchronised legs: before");
	check(at(33000) == 3 && near_to(out[1].time_current, 0.095f), "clock of synchronised legs: after");
	// No cycle with that clock: from the record on.
	b[2].time_current = 0.15f;
	check(at(33000) == 3 && out[1].slot == 0 && near_to(out[1].time_current, 0.2539f), "clock set to an unknown one");

	// It reached its power, or was closed, behind that.
	b[2] = cycle(0, 0x4cc, 1, BLC_FIXED, 1.f, 0.01f);
	SBlendState full = cycle(0, 0x4cc, 1, BLC_ACCRUE, 0.95f, 0.3f);
	check(BlendsBetween(&full, 1, b + 2, 1, 20000, gap, out, 8) == 1 && near_to(out[0].time_current, 0.32f) && out[0].amount == 1.f,
		"clock set: it reached its power");
	b[2] = cycle(0, 0x4cc, 1, BLC_FALLOFF, 0.97f, 0.01f);
	full.state = BLC_FIXED; full.amount = 1.f;
	check(BlendsBetween(&full, 1, b + 2, 1, 33000, gap, out, 8) == 1 && near_to(out[0].time_current, 0.005f) && near_to(out[0].amount, 0.985f),
		"clock set: it was closed behind that");
	// Not the same blend: the old one fell off and its place was taken by a new start of the motion.
	b[2] = cycle(0, 0x4cc, 1, BLC_ACCRUE, 0.03f, 0.01f);
	full.state = BLC_FALLOFF; full.amount = 0.5f;
	check(BlendsBetween(&full, 1, b + 2, 1, 33000, gap, out, 8) == 2, "a new start in the place of one that fell off");
	full.state = BLC_ACCRUE;
	check(BlendsBetween(&full, 1, b + 2, 1, 33000, gap, out, 8) == 2, "a new start: its share began again");
}

// Three records of one man in a take of the Bar, the middle one taken away: what is shown at its time is compared with it.
static void TestLeftOut()
{
	SBlendState out[8];
	const auto cycle = [](uint8_t slot, uint32_t motion, uint16_t part, uint8_t state, float amount, float time, uint8_t flags = BLF_PLAYING) {
		SBlendState b = Blend(BLK_CYCLE, state, 1);
		b.slot = slot; b.motion = motion; b.bone_or_part = part; b.amount = amount; b.time_current = time; b.flags = flags;
		b.power = b.speed = 1.f; b.accrue = 3.f; b.falloff = state == BLC_FALLOFF ? 3.f : 0.f; b.time_total = 1.f;
		return b;
	};
	// Every cycle of 'want' once, with its share and clock, and no other with a share above 0.2 %.
	const auto equal = [&](int n, const SBlendState* want, int wants, float apart) {
		int found = 0;
		for (int i = 0; i < n; ++i) {
			bool hit = false;
			for (int j = 0; j < wants && !hit; ++j)
				hit = out[i].slot == want[j].slot && out[i].motion == want[j].motion && fabsf(out[i].amount - want[j].amount) < apart &&
					fabsf(out[i].time_current - want[j].time_current) < 0.002f;
			if (!hit && out[i].amount > 0.002f)
				return false;
			found += hit;
		}
		return found == wants;
	};

	// 1. A cycle had just begun at the first record and is replaced by one in another slot: it does not go on up to the second.
	{
		const SBlendState a[2] = { cycle(1, 0x585, 0, BLC_FALLOFF, 0.4980f, 0.3618f), cycle(2, 0x5b6, 0, BLC_ACCRUE, 0.0600f, 0.2302f) };
		const SBlendState b[2] = { cycle(1, 0x585, 0, BLC_FALLOFF, 0.3062f, 0.4258f), cycle(7, 0x57e, 0, BLC_ACCRUE, 0.1499f, 0.2941f) };
		const SBlendState m[3] = { cycle(1, 0x585, 0, BLC_FALLOFF, 0.3931f, 0.3968f), cycle(2, 0x5b6, 0, BLC_FALLOFF, 0.0390f, 0.2651f),
			cycle(7, 0x57e, 0, BLC_ACCRUE, 0.0630f, 0.2651f) };
		check(equal(BlendsBetween(a, 2, b, 2, 35000, 64000, out, 8), m, 3, 0.002f), "left out: closed in the gap, falls from there");
	}
	// 2. By one in its own slot: it had ended before that one began.
	{
		const SBlendState a[2] = { cycle(1, 0x57e, 0, BLC_FALLOFF, 0.9521f, 0.6301f), cycle(2, 0x57f, 0, BLC_ACCRUE, 0.f, 0.6141f) };
		const SBlendState b[2] = { cycle(1, 0x57e, 0, BLC_FALLOFF, 0.7633f, 0.6930f), cycle(2, 0x585, 0, BLC_ACCRUE, 0.0720f, 0.024f) };
		const SBlendState m[2] = { cycle(1, 0x57e, 0, BLC_FALLOFF, 0.8352f, 0.6690f), cycle(2, 0x585, 0, BLC_ACCRUE, 0.f, 0.f) };
		const int n = BlendsBetween(a, 2, b, 2, 39100, 63000, out, 8);
		check(equal(n, m, 2, 0.002f), "left out: its slot was taken");
	}
	// Its slot is taken at the record itself: in the frame between it was drawn with what it had risen to, and ended before b. The
	// part is never without a cycle (three pictures of live men in the Bar, 37 to 118 mm off without it).
	{
		const SBlendState a[2] = { cycle(1, 0x585, 0, BLC_FALLOFF, 0.0600f, 0.6836f), cycle(4, 0x4a3, 0, BLC_ACCRUE, 0.f, 0.f) };
		const SBlendState b[1] = { cycle(4, 0x5ae, 0, BLC_ACCRUE, 0.f, 0.f) };
		const SBlendState m[2] = { cycle(1, 0x585, 0, BLC_FALLOFF, 0.0147f, 0.6987f), cycle(4, 0x4a3, 0, BLC_ACCRUE, 0.0453f, 0.0151f) };
		check(equal(BlendsBetween(a, 2, b, 1, 15100, 36000, out, 8), m, 2, 0.002f), "its slot was taken at the record: it rises first");
		check(BlendsBetween(a, 2, b, 1, 35000, 36000, out, 8) == 1 && out[0].amount < 0.004f, "its slot was taken at the record: it ends with it");
	}
	// 3. The clock of the torso was set forwards: the new cycle of the legs has it, and its share tells since when.
	{
		const SBlendState a[2] = { cycle(5, 0x518, 0, BLC_ACCRUE, 0.8965f, 0.7954f), cycle(1, 0x4fd, 1, BLC_ACCRUE, 0.8965f, 0.7954f) };
		const SBlendState b[3] = { cycle(5, 0x518, 0, BLC_FALLOFF, 0.8876f, 0.8583f), cycle(0, 0x516, 0, BLC_ACCRUE, 0.0480f, 1.18f),
			cycle(1, 0x4fd, 1, BLC_FIXED, 1.f, 1.18f) };
		const SBlendState m[3] = { cycle(5, 0x518, 0, BLC_FALLOFF, 0.9355f, 0.8423f), cycle(0, 0x516, 0, BLC_ACCRUE, 0.f, 1.164f),
			cycle(1, 0x4fd, 1, BLC_FIXED, 1.f, 1.164f) };
		check(equal(BlendsBetween(a, 2, b, 3, 47100, 63000, out, 8), m, 3, 0.002f), "left out: clock set forwards, after");
		BlendsBetween(a, 2, b, 3, 30000, 63000, out, 8);
		check(fabsf(out[1].time_current - 0.8254f) < 1e-4f, "clock set forwards: the old clock before");
		const SBlendState alone[2] = { b[0], b[2] };
		BlendsBetween(a, 2, alone, 2, 31500, 63000, out, 8);
		check(fabsf(out[1].time_current - 0.9877f) < 1e-4f, "clock set forwards, nothing tells when: evenly");
	}
	// 4. A cycle that began and was closed again in the gap rises and falls, and the torso had its clock all the time.
	{
		const SBlendState a[2] = { cycle(4, 0x57e, 0, BLC_FIXED, 1.f, 0.8716f), cycle(0, 0x53b, 1, BLC_FIXED, 1.f, 0.8716f) };
		const SBlendState b[4] = { cycle(4, 0x57e, 0, BLC_FALLOFF, 0.8352f, 0.9376f), cycle(2, 0x57e, 0, BLC_FALLOFF, 0.0450f, 0.0421f),
			cycle(1, 0x57e, 0, BLC_ACCRUE, 0.f, 0.f), cycle(0, 0x53b, 1, BLC_FIXED, 1.f, 0.f) };
		const int n = BlendsBetween(a, 2, b, 4, 33000, 66000, out, 8);
		check(n == 3 && out[1].slot == 0 && fabsf(out[1].time_current - 0.0091f) < 1e-4f && out[2].slot == 2 && fabsf(out[2].amount - 0.027f) < 0.001f,		// 0.018 in the take
			"left out: the clock of the legs before the last");
	}
}

// The amount of a blend that goes on but turns between the two records: it rises as the engine raises it, then falls.
static void TestTurn()
{
	SBlendState a = Blend(BLK_CYCLE, BLC_ACCRUE, 1), b = a, out;
	a.power = b.power = 1.f; a.accrue = b.accrue = 3.f; a.falloff = b.falloff = 3.f;
	a.amount = 0.15f; b.amount = 0.147f; b.state = BLC_FALLOFF; b.time_current += 0.035f;		// measured in the Bar: 0.201 at 17 ms
	BlendBetween(a, &b, 17000, 35000, out);
	check(fabsf(out.amount - 0.201f) < 0.0005f, "turn: still rising");
	BlendBetween(a, &b, 30000, 35000, out);
	check(fabsf(out.amount - 0.162f) < 0.0005f, "turn: falling");
	BlendBetween(a, &b, 0, 35000, out);
	check(out.amount == a.amount, "turn: meets the first record");
	BlendBetween(a, &b, 35000, 35000, out);
	check(out.amount == b.amount, "turn: meets the second record");
	a.amount = 1.f; a.state = BLC_FIXED; b.amount = 0.97f;
	BlendBetween(a, &b, 20000, 35000, out);
	check(out.amount == 1.f, "turn: full until it falls");
	a.amount = 0.97f; a.state = BLC_ACCRUE; b.amount = 1.f; b.state = BLC_FIXED;
	BlendBetween(a, &b, 5000, 35000, out);
	check(fabsf(out.amount - 0.985f) < 1e-5f, "turn: full before the second record");
	BlendBetween(a, &b, 20000, 35000, out);
	check(out.amount == 1.f, "turn: full");
	// The rates do not lead from one record to the other (a file may say so), or the gap is longer than a step: linear.
	b.amount = 1.2f; b.power = 1.2f;
	BlendBetween(a, &b, 17500, 35000, out);
	check(fabsf(out.amount - 1.085f) < 1e-4f, "turn: linear where the rates do not fit");
	b.amount = 1.f;
	BlendBetween(a, &b, 100000, 200000, out);
	check(fabsf(out.amount - 0.985f) < 1e-4f, "turn: linear over a long gap");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	TestHand();
	TestSteps();
	TestModel();
	TestRecorder();
	TestBetween();
	TestAppear();
	TestClockSet();
	TestLeftOut();
	TestTurn();
	printf("%d checks, %d failed\n%s\n", g_checks, g_fail, g_fail ? "FAILED" : "all ok");
	return g_fail ? 1 : 0;
}
