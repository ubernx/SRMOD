#pragma once

// The clock of animation blends (design E.6a "Blend clocks"): one
// rule for the recorder's mirror, the reader and the player. U is the engine time of a blend state: dwTimeGlobal at
// the sample minus the age of the record.
//
// Header only and standard library types only, because the player in xrGame.dll compiles it too. Nothing allocates,
// nothing throws.
//
// The reader must come to exactly the state that the recorder's mirror had, or a blend ends for one of them only and
// the clocks of the next TICK do not fit. Under /fp:fast the compiler may order a product differently at every place
// where a function is expanded, so this file asks for the strict order.

#include <stdint.h>

#ifdef _MSC_VER
#pragma float_control(precise, on, push)
#endif

namespace srmd {

// The values of CBlend::ECurvature (SkeletonAnimated.h). A file holds the last three only.
enum EBlendCurve : uint8_t { BLC_FREE = 0, BLC_FIXED = 1, BLC_ACCRUE = 2, BLC_FALLOFF = 3 };
enum EBlendKind : uint8_t { BLK_CYCLE = 0, BLK_FX = 1 };
enum EBlendFlag : uint8_t { BLF_PLAYING = 1, BLF_STOP_AT_END = 2 };

// One live blend: the fields of one item of WORLD BLENDS, in its order.
struct SBlendState
{
	uint8_t slot;				// place in the engine's pool, 0 to 63: the identity of the blend from record to record
	uint32_t motion;			// MotionID::val
	uint8_t kind;				// EBlendKind
	uint16_t bone_or_part;		// cycle: part; fx: bone
	uint8_t state;				// EBlendCurve
	uint8_t flags;				// EBlendFlag
	float amount, power, accrue, falloff;
	float time_current, time_total;		// seconds
	float speed;
};

// The engine advances a blend by at most this much in one update.
const int64_t kBlendMaxStepUs = 66000;

// The per-blend body of CKinematicsAnimated::UpdateTracks (SkeletonAnimated.cpp) with dt = dt_us, however large.
// 'ended' tells that the engine would have removed the blend; its state is BLC_FREE then. A dt of 0 or less changes
// nothing: the engine returns before its loops when its clock has not moved.
inline void AdvanceBlend(SBlendState& b, int64_t dt_us, bool& ended)
{
	const float kFrame = 1.f / 30.f;		// SAMPLE_SPF
	ended = false;
	if (dt_us <= 0)
		return;
	const float dt = (float)dt_us / 1000000.f;

	if (b.kind == BLK_FX) {
		if (!(b.flags & BLF_PLAYING))
			return;
		b.time_current += dt * b.speed;
		switch (b.state) {
		case BLC_FIXED:
			b.state = BLC_FALLOFF;
			break;
		case BLC_ACCRUE:
			b.amount += dt * b.accrue * b.power * b.speed;
			if (b.amount >= b.power) {
				b.amount = b.power;
				b.state = BLC_FIXED;
			}
			break;
		case BLC_FALLOFF:
			b.amount -= dt * b.falloff * b.power * b.speed;
			ended = b.amount <= 0.f;
			break;
		}
	}
	else {
		if (b.flags & BLF_PLAYING)
			b.time_current += dt * b.speed;
		if (b.state == BLC_ACCRUE || b.state == BLC_FIXED) {
			b.amount += dt * b.accrue * b.power;
			if ((b.flags & BLF_STOP_AT_END) && b.time_current > b.time_total - kFrame) {
				b.time_current = b.time_total - kFrame;
				b.flags = (uint8_t)(b.flags & ~BLF_PLAYING);
				b.state = BLC_FIXED;
			}
			// An accruing blend turns fixed when it reaches its power exactly, a fixed one stays there.
			if (b.amount >= b.power) {
				b.amount = b.power;
				b.state = BLC_FIXED;
			}
		}
		else if (b.state == BLC_FALLOFF) {
			b.amount -= dt * b.falloff * b.power;
			ended = b.amount <= 0.f;
		}
	}
	if (ended)
		b.state = BLC_FREE;
}

// One update of the engine after 'gap_us' of its clock: one step with min(gap, 66 ms). Ended blends leave the list, the
// others keep their order. The recorder clock (flag bit 0 of BLENDS and TICK) has no limit and uses AdvanceBlend.
inline void AdvanceBlends(SBlendState* list, int& n, int64_t gap_us)
{
	const int64_t step = gap_us < kBlendMaxStepUs ? gap_us : kBlendMaxStepUs;
	int kept = 0;
	for (int i = 0; i < n; ++i) {
		bool ended;
		SBlendState b = list[i];
		AdvanceBlend(b, step, ended);
		if (!ended)
			list[kept++] = b;
	}
	n = kept;
}

// The amount between two records of one blend that reached its power or began to fall off in between. Then it is not on
// the line between the two: it rose by its own rate up to its power, and fell by its own. Linear stays where these rates do
// not lead from one record to the other, and over a gap that is longer than one step of the engine.
inline void BlendTurn(const SBlendState& a, const SBlendState& b, int64_t since_us, int64_t gap_us, float& amount)
{
	if (a.state == b.state || a.state == BLC_FALLOFF || b.state == BLC_ACCRUE || gap_us > kBlendMaxStepUs || a.power != b.power)
		return;
	const float rate = a.power * (a.kind == BLK_FX ? a.speed : 1.f), gap = (float)gap_us / 1000000.f, since = (float)since_us / 1000000.f;
	const float up = a.accrue * rate, down = b.state == BLC_FALLOFF ? b.falloff * rate : 0.f;
	if (!(up >= 0.f && down >= 0.f && a.amount + up * gap >= b.amount && b.amount + down * gap >= a.amount))
		return;
	float now = a.amount + up * since;
	const float later = b.amount + down * (gap - since);
	if (now > a.power)
		now = a.power;
	if (a.amount <= a.power && b.amount <= a.power)
		amount = now < later ? now : later;
}

// Is it the same blend that goes on from a to b? A clock that ran back is a new one, or was set (BlendClockSet).
inline bool BlendGoesOn(const SBlendState& a, const SBlendState& b)
{
	return b.slot == a.slot && b.motion == a.motion && b.kind == a.kind && b.bone_or_part == a.bone_or_part &&
		b.time_current >= a.time_current;
}

// The blend 'a' of one record, 'since_us' after its U. 'next_or_null' is the blend in the same slot of the next record
// of this puppet, 'gap_us' later; null when there is no such record or blend. The same blend in both moves linearly
// and meets both; every other one is stepped with min(since, 66 ms). out.state is BLC_FREE when that step ended the blend:
// the caller leaves it out. 'out' may be one of the inputs.
inline void BlendBetween(const SBlendState& a, const SBlendState* next_or_null, int64_t since_us, int64_t gap_us,
	SBlendState& out)
{
	const SBlendState* const b = next_or_null;
	if (b && BlendGoesOn(a, *b)) {
		float time = a.time_current, amount = a.amount;
		if (since_us >= gap_us) {
			time = b->time_current;
			amount = b->amount;
		}
		else if (since_us > 0) {
			const float f = (float)since_us / (float)gap_us;
			time += (b->time_current - time) * f;
			amount += (b->amount - amount) * f;
			BlendTurn(a, *b, since_us, gap_us, amount);
		}
		out = a;
		out.time_current = time;
		out.amount = amount;
		return;
	}
	bool ended;
	out = a;
	AdvanceBlend(out, since_us < kBlendMaxStepUs ? since_us : kBlendMaxStepUs, ended);
}

// A blend that the record before does not hold, 'before_us' before the record that brings it. False: it had not begun,
// or nothing tells when it did; it is shown from its record on then.
inline bool BlendAppears(const SBlendState& b, int64_t before_us, int64_t gap_us, SBlendState& out)
{
	const float d = (float)before_us / 1000000.f;
	out = b;
	if (b.state == BLC_ACCRUE) {
		// The share tells the start, also when the game set the clock to that of another blend.
		out.amount = b.amount - d * b.accrue * b.power * (b.kind == BLK_FX ? b.speed : 1.f);
		if (!(out.amount > 0.f))
			return false;
	}
	else {
		const float gap = (float)gap_us / 1000000.f;
		if (!(b.flags & BLF_PLAYING) || !(b.speed > 0.f) || b.time_current > gap * b.speed || d * b.speed > b.time_current)
			return false;
	}
	if (b.flags & BLF_PLAYING) {
		out.time_current = b.time_current - d * b.speed;
		if (out.time_current < 0.f)
			out.time_current = 0.f;
	}
	return true;
}

// Is b the cycle a, whose clock the game set in the gap, back or forwards? The stalkers' torso takes the clock of their legs,
// whenever these begin a cycle (CStalkerAnimationPair::synchronize). It is one blend then and its share goes on; a new start in
// its slot begins its share again.
inline bool BlendClockSet(const SBlendState& a, const SBlendState& b, int64_t gap_us)
{
	const float gap = (float)gap_us / 1000000.f;
	if (b.slot != a.slot || b.motion != a.motion || b.kind != BLK_CYCLE || a.kind != BLK_CYCLE || b.bone_or_part != a.bone_or_part ||
		b.power != a.power || b.speed != a.speed || b.accrue != a.accrue || a.state == BLC_FALLOFF)
		return false;
	if (b.time_current >= a.time_current && b.time_current <= a.time_current + gap * a.speed + 0.002f)
		return false;
	if (b.state == BLC_ACCRUE)
		return a.state == BLC_ACCRUE && b.amount >= a.amount;
	return b.state != BLC_FIXED || a.amount + gap * a.accrue * a.power >= b.amount - 0.002f;
}

// Is b[j] a cycle that the record a does not hold?
inline bool BlendIsNew(const SBlendState* a, int na, const SBlendState& b, int64_t gap_us)
{
	for (int k = 0; k < na; ++k)
		if (BlendGoesOn(a[k], b) || BlendClockSet(a[k], b, gap_us))
			return false;
	return b.kind == BLK_CYCLE;
}

// How long before the record b its new cycle j began; -1: nothing tells. The share tells it, or the clock of one that was closed
// again, if it can have begun at 0. closed_us: how long before b that was, at the latest the begin of the cycle of its part that still rises.
inline int64_t BlendAge(const SBlendState* b, int nb, int j, int64_t gap_us, int64_t& closed_us)
{
	const SBlendState& x = b[j];
	const float gap = (float)gap_us / 1000000.f, rate = x.accrue * x.power;
	float closed = 0.f, age = -1.f;
	if (x.state == BLC_FALLOFF)
		for (int k = 0; k < nb; ++k) {
			const float other = b[k].accrue * b[k].power;
			if (b[k].kind == BLK_CYCLE && b[k].bone_or_part == x.bone_or_part && b[k].state == BLC_ACCRUE && other > 0.f)
				closed = b[k].amount / other;
		}
	if (closed > gap)
		closed = gap;
	const float clock = x.speed > 0.f ? x.time_current / x.speed + (x.flags & BLF_PLAYING ? 0.f : closed) : -1.f;
	if (x.state != BLC_ACCRUE && clock >= closed && clock <= gap) {
		age = clock;
		// It may have been closed before the cycle began that rises now, by an unseen one: its share tells.
		const float turn = rate + x.falloff * x.power;
		if (x.state == BLC_FALLOFF && x.flags & BLF_PLAYING && rate > 0.f && age * rate - x.amount > closed * turn)
			closed = (age * rate - x.amount) / turn;
	}
	else if (x.state != BLC_FIXED && rate > 0.f)
		age = closed + (x.amount + closed * x.falloff * x.power) / rate;
	closed_us = (int64_t)(closed * 1000000.f);
	return age < 0.f ? -1 : age < gap ? (int64_t)(age * 1000000.f) : gap_us;
}

// The new cycle b[j], which was closed again in the gap, 'before_us' before b: it rose, and it falls since it was closed.
inline bool BlendRoseAndFell(const SBlendState* b, int nb, int j, int64_t before_us, int64_t gap_us, SBlendState& out)
{
	int64_t closed;
	const int64_t age = BlendAge(b, nb, j, gap_us, closed);
	if (before_us > age)
		return false;
	out = b[j];
	const int64_t falls = before_us < closed ? before_us : closed, rises = before_us - falls;
	const float up = (float)rises / 1000000.f, down = (float)falls / 1000000.f;
	out.amount += down * out.falloff * out.power - up * out.accrue * out.power;
	if (!(out.amount > 0.f))
		return false;
	out.time_current -= (up + (out.flags & BLF_PLAYING ? down : 0.f)) * out.speed;
	if (out.time_current < 0.f)
		out.time_current = 0.f;
	if (rises > 0) {
		out.state = BLC_ACCRUE;
		out.flags |= BLF_PLAYING;
	}
	return true;
}

// The cycle a[i] was not falling off and the record b does not hold it any more: a newer cycle of its part closed it
// (LL_FadeCycle). It goes on up to the begin of the first such cycle that b tells of and falls off from there. If it cannot have
// ended by b then, or before a newer one took its slot, it was closed earlier, by one that came and went unseen: in time to end.
// False: b tells of no newer cycle.
inline bool BlendClosed(const SBlendState* a, int na, const SBlendState* b, int nb, int i, int64_t since_us, int64_t gap_us, SBlendState& out)
{
	if (a[i].kind != BLK_CYCLE || (a[i].state != BLC_ACCRUE && a[i].state != BLC_FIXED))
		return false;
	int64_t close = -1, end = gap_us, closed;
	float fall = a[i].accrue;
	for (int j = 0; j < nb; ++j) {
		if (b[j].kind != BLK_CYCLE || b[j].bone_or_part != a[i].bone_or_part)
			continue;
		if (b[j].state == BLC_FALLOFF)
			fall = b[j].falloff;
		if (!BlendIsNew(a, na, b[j], gap_us))
			continue;
		const int64_t age = BlendAge(b, nb, j, gap_us, closed);
		const int64_t begin = gap_us - (age > 0 ? age : 0);
		if (b[j].slot == a[i].slot && begin < end)
			end = begin;
		if (close < 0 || begin < close)
			close = begin;
	}
	if (close < 0)
		return false;
	const float up = a[i].state == BLC_ACCRUE ? a[i].accrue * a[i].power : 0.f, down = fall * a[i].power;
	const float last = up + down > 0.f ? (down * (float)end / 1000000.f - a[i].amount) / (up + down) * 1000000.f : 0.f;
	if (last < (float)close)
		close = last > 0.f ? (int64_t)last : 0;
	bool ended;
	out = a[i];
	AdvanceBlend(out, since_us < close ? since_us : close, ended);
	if (since_us > close) {
		out.state = BLC_FALLOFF;
		out.falloff = fall;
		if (out.flags & BLF_STOP_AT_END)
			out.flags = (uint8_t)(out.flags & ~BLF_PLAYING);
		AdvanceBlend(out, since_us - close, ended);
	}
	return true;
}

// The clock of a cycle that both records hold and whose clock was set to that of b[i] in between. The new cycle of another part
// that has the same clock names the part it follows: its clock is that of the newest new cycle of that part at any time, and the
// old one goes on before the first of them. Without such a cycle: since the clock was 0, if that lies in the gap, else at b.
// False: a clock that was set forwards, and nothing tells when.
inline bool BlendSetClock(const SBlendState* a, int na, const SBlendState* b, int nb, const SBlendState& x, int i, int64_t since_us,
	int64_t gap_us, float& time, bool& old)
{
	const int64_t before = gap_us - since_us;
	int part = -1, newest = -1;
	for (int j = 0; j < nb && part < 0; ++j) {
		const float apart = b[j].time_current - b[i].time_current;
		if (b[j].bone_or_part != b[i].bone_or_part && b[j].state == BLC_ACCRUE && apart < 0.001f && apart > -0.001f && BlendIsNew(a, na, b[j], gap_us))
			part = b[j].bone_or_part;
	}
	old = true;
	if (part < 0) {
		if (b[i].time_current >= x.time_current)
			return false;
		const float age = b[i].speed > 0.f && b[i].flags & BLF_PLAYING ? b[i].time_current / b[i].speed * 1000000.f : 0.f;
		old = !(age <= (float)gap_us && (float)before <= age);
		newest = i;
	}
	int64_t least = gap_us + 1, closed;
	for (int j = 0; j < nb && part >= 0; ++j) {
		if (b[j].bone_or_part != part || !BlendIsNew(a, na, b[j], gap_us))
			continue;
		const int64_t age = BlendAge(b, nb, j, gap_us, closed);
		if (age >= before && age < least) {
			least = age;
			newest = j;
			old = false;
		}
	}
	if (!old)
		time = b[newest].flags & BLF_PLAYING ? b[newest].time_current - (float)before / 1000000.f * b[newest].speed : b[newest].time_current;
	if (time < 0.f)
		time = 0.f;
	return true;
}

// A blend of both records whose clock was set: its share as in BlendBetween, its clock by BlendSetClock. False as there.
inline bool BlendOverClockSet(const SBlendState* a, int na, const SBlendState* b, int nb, const SBlendState& x, int i, int64_t since_us,
	int64_t gap_us, SBlendState& out)
{
	float time = 0.f;
	bool old, ended;
	if (!BlendSetClock(a, na, b, nb, x, i, since_us, gap_us, time, old))
		return false;
	SBlendState share = b[i];
	share.time_current = x.time_current;
	BlendBetween(x, &share, since_us, gap_us, share);
	out = x;
	if (old) {
		AdvanceBlend(out, since_us < kBlendMaxStepUs ? since_us : kBlendMaxStepUs, ended);
		out.state = x.state;
	}
	else {
		out.flags = b[i].flags;
		out.time_current = time;
	}
	out.amount = share.amount;
	return true;
}

// All blends 'since_us' after the record a, which 'gap_us' later is followed by the record b (nb 0: by none, or by an
// empty one; gap_us 0: by none). Those of both follow BlendBetween or BlendOverClockSet, those that begin in the gap are shown from their
// start on, a cycle that the game closed ends where the first unmixed new cycle of its part begins (LL_CloseCycle).
// Two blends with one slot may be shown: the end of one and the begin of the next. Writes at most 'cap'.
inline int BlendsBetween(const SBlendState* a, int na, const SBlendState* b, int nb, int64_t since_us, int64_t gap_us,
	SBlendState* out, int cap)
{
	if (gap_us <= 0 || since_us <= 0)		// at its record the state is the record
		nb = 0;
	int n = 0;
	SBlendState o;
	for (int i = 0; i < na && n < cap; ++i) {
		const SBlendState* partner = nullptr;
		for (int j = 0; j < nb && !partner; ++j)
			if (BlendGoesOn(a[i], b[j]))
				partner = &b[j];
		bool set = false;
		for (int j = 0; j < nb && !set; ++j)
			set = BlendClockSet(a[i], b[j], gap_us) && BlendOverClockSet(a, na, b, nb, a[i], j, since_us, gap_us, out[n]);
		if (set) {
			++n;
			continue;
		}
		if (!partner && a[i].kind == BLK_CYCLE && nb) {
			bool ended, closed = false;
			o = a[i];
			AdvanceBlend(o, gap_us < kBlendMaxStepUs ? gap_us : kBlendMaxStepUs, ended);
			for (int j = 0; j < nb && !ended && !closed; ++j) {
				if (b[j].kind != BLK_CYCLE || b[j].bone_or_part != a[i].bone_or_part || b[j].state != BLC_FIXED)
					continue;
				closed = BlendIsNew(a, na, b[j], gap_us) && BlendAppears(b[j], gap_us - since_us, gap_us, o);
			}
			if (closed)
				continue;
		}
		if (partner || !BlendClosed(a, na, b, nb, i, since_us, gap_us, o))
			BlendBetween(a[i], partner, since_us, gap_us, o);
		if (o.state != BLC_FREE)
			out[n++] = o;
	}
	for (int j = 0; j < nb && n < cap; ++j) {
		const int64_t before = gap_us - since_us;
		bool held = false;
		for (int k = 0; k < na && !held; ++k)
			held = BlendGoesOn(a[k], b[j]) || BlendClockSet(a[k], b[j], gap_us);
		const bool again = b[j].kind == BLK_CYCLE && b[j].state == BLC_FALLOFF;
		if (!held && (again ? BlendRoseAndFell(b, nb, j, before, gap_us, o) : BlendAppears(b[j], before, gap_us, o)))
			out[n++] = o;
	}
	return n;
}

}	// namespace srmd

#ifdef _MSC_VER
#pragma float_control(pop)
#endif
