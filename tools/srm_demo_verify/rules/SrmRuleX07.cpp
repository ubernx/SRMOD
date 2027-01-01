// X7 (F.6): statistics of the actor's motion, for the reader of a report: the highest speed, the highest speed over
// ground, the highest acceleration and the highest jump of the take, each with its time. Listed, never a finding: the
// exploits of the game stay (R10), and what is fast enough to be odd is for a person to say.
//
// Speeds are the velocity words of the samples. The acceleration is the change of the velocity between two samples at
// most 100 ms apart. The height of a jump is the highest point above the last sample on the ground while the real
// state says jump or fall (EMoveCommand mcJump, mcFall; a step off an edge has none). Samples of a dead actor, of one
// in a vehicle or turret, and pairs across a load, a teleport or lost records do not count.

#include <math.h>

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kMaxCuts = 1u << 16 };
const uint32_t kAirborne = 1u << 7 | 1u << 8;
const uint64_t kPairUs = 100000;

struct SBest
{
	double value;
	uint64_t t_us;
	void Offer(double v, uint64_t t)
	{
		if (v > value) {
			value = v;
			t_us = t;
		}
	}
};

class CRuleX07 : public IRule
{
public:
	CRuleX07()
		: m_seq(~0u), m_have_base(false), m_epoch(~0u), m_gap(false), m_cut_at(0), m_have_prev(false), m_prev_t(0), m_in_air(false), m_ground(0),
		m_samples(0)
	{
	}

	uint64_t Streams() const override { return (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_ACTOR); }

	void Record(const STakeFacts&, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (h.flags & BF_GAP)
			m_gap = true;
		if (h.epoch != m_epoch) {
			m_epoch = h.epoch;
			m_have_prev = false;
		}
		if (h.type == BT_EVT) {
			if (type == EVT_GAP)
				m_gap = true;
			if ((type == EVT_TELEPORT || type == EVT_QUICKLOAD || type == EVT_KERNEL || type == EVT_LEVEL) && !m_cuts.Push(t, kMaxCuts))
				m_full = m_gap = true;		// the rest of the group is left out
			return;
		}
		if (type != ACTOR_A)
			return;
		if (h.seq != m_seq) {
			m_seq = h.seq;
			m_base = SActorRec();
			m_have_base = true;
		}
		SActorRec a;
		if (!m_have_base || !Decode(body, n, m_base, a)) {
			m_have_base = m_have_prev = false;
			return;
		}
		m_base = a;
		for (; m_cut_at < m_cuts.Count() && m_cuts[m_cut_at] <= t; ++m_cut_at)
			m_have_prev = false;
		if ((a.word[AW_FLAGS] & (ACF_PRESENT | ACF_ALIVE | ACF_IN_HOLDER)) != (ACF_PRESENT | ACF_ALIVE) || m_gap) {
			m_have_prev = false;
			return;
		}
		++m_samples;
		const double x = BitsFloat(a.word[AW_VELOCITY]), y = BitsFloat(a.word[AW_VELOCITY + 1]), z = BitsFloat(a.word[AW_VELOCITY + 2]);
		m_speed.Offer(sqrt(x * x + y * y + z * z), t);
		m_ground_speed.Offer(sqrt(x * x + z * z), t);
		const double height = BitsFloat(a.word[AW_POSITION + 1]);
		const bool air = (a.word[AW_REAL_STATE] & kAirborne) != 0;
		if (m_have_prev) {
			if (t > m_prev_t && t - m_prev_t <= kPairUs) {
				const double dx = x - BitsFloat(m_prev.word[AW_VELOCITY]), dy = y - BitsFloat(m_prev.word[AW_VELOCITY + 1]),
					dz = z - BitsFloat(m_prev.word[AW_VELOCITY + 2]);
				m_acceleration.Offer(sqrt(dx * dx + dy * dy + dz * dz) * 1e6 / double(t - m_prev_t), t);
			}
			if (air && !m_in_air && !(m_prev.word[AW_REAL_STATE] & kAirborne)) {
				m_in_air = true;
				m_ground = BitsFloat(m_prev.word[AW_POSITION + 1]);
			}
		} else {
			m_in_air = false;
		}
		if (!air)
			m_in_air = false;
		if (m_in_air)
			m_jump.Offer(height - m_ground, t);
		m_have_prev = true;
		m_prev = a;
		m_prev_t = t;
	}

	void Seal(const STakeFacts&, const SSealPayload&) override
	{
		if (m_cut_at < m_cuts.Count() || m_gap)
			m_have_prev = false;
		m_cuts.Truncate(0);
		m_cut_at = 0;
		m_gap = false;
	}

	bool Finish(const STakeFacts&, CRuleOut& out) override
	{
		if (m_full)
			out.Add("X7", VR_UNKNOWN, 0, "too many event records; some actor records were not looked at");
		if (!m_samples) {
			out.Add("X7", VR_UNKNOWN, 0, "no actor records");
			return true;
		}
		char v[4][32], at[4][32];
		const SBest* const best[4] = { &m_speed, &m_ground_speed, &m_acceleration, &m_jump };
		for (int i = 0; i < 4; ++i) {
			RuleTenths(best[i]->value, v[i], sizeof(v[i]));
			FormatDemoTime(best[i]->t_us, true, at[i], sizeof(at[i]));
		}
		out.Add("X7", VR_LISTED, 0, "highest speed %s m/s at %s, over ground %s m/s at %s, acceleration %s m/s2 at %s, jump %s m at %s",
			v[0], at[0], v[1], at[1], v[2], at[2], v[3], at[3]);
		return true;
	}

private:
	uint32_t m_seq;
	bool m_have_base;
	SActorRec m_base = {};
	uint32_t m_epoch;
	bool m_gap;
	CVerifyArray<uint64_t> m_cuts;		// of the open group
	uint32_t m_cut_at;
	bool m_have_prev;
	SActorRec m_prev = {};
	uint64_t m_prev_t;
	bool m_in_air;
	double m_ground;
	uint32_t m_samples;
	bool m_full = false;
	SBest m_speed = {}, m_ground_speed = {}, m_acceleration = {}, m_jump = {};
};

}	// namespace

IRule* MakeRuleX07() { return new (std::nothrow) CRuleX07; }

}	// namespace srmd
