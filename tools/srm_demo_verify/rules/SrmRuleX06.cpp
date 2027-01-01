// X6 (F.6): the actor moves by his velocity. Between two ACTOR samples the physics moved him for the game time of the
// frames between them (fTimeDelta: the engine's clamp to 0.1 s is in it) with a velocity that went from the one sample's
// to the other's. A boost, an anomaly, a fall or a lift has the velocity to match; a position that something wrote has not.
//
// Only single steps are looked at, each against the velocity in the file itself. What many steps add up to is not looked at.
//
// The step is compared with the mean velocity times that time. What an honest game leaves open is added to the limit
// x6_step_m: half the change of the velocity times the time (a landing within the interval), and the time that the
// samples do not say (whether the physics of the last frame ran before or after the sample, as it does on another
// thread, and one physics step: 1 / ph_frequency seconds as the variable records name it, 10 ms when they do not).
//
// Findings: a step above that without a TELEPORT, QUICKLOAD, KERNEL or LEVEL record between the samples. A new start,
// not judged: another epoch, lost records, a dead actor (the ragdoll moves him), an actor in a vehicle or turret and the
// sample after it (the exit writes his place), samples more than x6_apart_ms apart. ph_timefactor is not put in: X5 and X8
// watch it, and at 1 it changes nothing.

#include <math.h>

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kMaxFrames = 1u << 17, kMaxCuts = 1u << 16, kMaxLines = 4 };
const double kStepSeconds = 0.01, kLongestStep = 0.1;	// no variable record makes a step longer than one frame

struct SFrameAt { uint64_t t_us; double delta; };

class CRuleX06 : public IRule
{
public:
	CRuleX06()
		: m_ready(false), m_limit(0), m_apart_us(0), m_seq_frame(~0u), m_have_base(false), m_seq_actor(~0u), m_have_actor(false), m_epoch(~0u),
		m_gap(false), m_frame_at(0), m_cut_at(0), m_sum(0), m_last(0), m_frames(0), m_have_prev(false), m_prev_t(0),
		m_prev_last(0), m_actors(0), m_checked(0), m_bad(0), m_full(false)
	{
	}

	uint64_t Streams() const override
	{
		return (uint64_t(1) << BT_DICT) | (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_FRAME) | (uint64_t(1) << BT_ACTOR);
	}

	// EVT, FRAME, ACTOR: what lies between two samples is known when the second one comes.
	void Record(const STakeFacts& f, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (!m_ready) {
			m_ready = true;
			const int64_t m = f.policy->LimitMicro("x6_step_m", 300000);
			m_limit = m > 0 ? double(m) * 1e-6 : 0;
			const int64_t apart = f.policy->LimitMicro("x6_apart_ms", 1000000000);
			m_apart_us = apart > 0 ? uint64_t(apart / 1000) : 0;
		}
		if (h.type == BT_DICT || h.type == BT_EVT)
			m_variables.Record(h.type, t, type, body, n);
		if (h.type == BT_DICT)
			return;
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
				m_full = m_gap = true;		// the rest of the group is not compared
		} else if (h.type == BT_FRAME) {
			Frame(h, t, type, body, n);
		} else if (type == ACTOR_A) {
			if (h.seq != m_seq_actor) {
				m_seq_actor = h.seq;
				m_actor = SActorRec();
				m_have_actor = true;
			}
			SActorRec a;
			if (!m_have_actor || !Decode(body, n, m_actor, a)) {
				m_have_actor = false;
				m_have_prev = false;
				return;
			}
			m_actor = a;
			Actor(t, a);
		}
	}

	void Seal(const STakeFacts&, const SSealPayload&) override
	{
		Pass(~0ull);
		m_queue.Truncate(0);
		m_cuts.Truncate(0);
		m_frame_at = m_cut_at = 0;
		if (m_gap)
			m_have_prev = false;
		m_gap = false;
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		m_variables.Told("X6", out);
		if (m_full || m_variables.Full())
			out.Add("X6", VR_UNKNOWN, 0, "too many frame or event records; some were not looked at");
		if (!m_actors || !m_frames) {
			out.Add("X6", VR_UNKNOWN, 0, m_actors ? "no frame records" : "no actor records");
			return true;
		}
		if (m_bad) {
			const bool tools = (f.features & kRuleWorldTools) != 0;
			for (uint32_t i = 0; i < m_bad && i < kMaxLines; ++i) {
				char a[32], b[32], c[32];
				RuleTenths(m_first[i].metres, a, sizeof(a));
				RuleTenths(m_first[i].off, c, sizeof(c));
				FormatDemoTime(m_first[i].t_us, true, b, sizeof(b));
				out.Add("X6", tools ? VR_PASS : VR_FINDING, m_first[i].t_us, "position step of %s m, %s m away from what the velocity gives, at %s%s", a, c, b,
					tools ? "; the TAS mark names tools that move the actor" : "");
			}
			if (m_bad > kMaxLines)
				out.Add("X6", tools ? VR_PASS : VR_FINDING, 0, "%u more position steps", m_bad - kMaxLines);
			return true;
		}
		if (!m_checked) {
			out.Add("X6", VR_UNKNOWN, 0, "%u actor samples, no two of them to compare", m_actors);
			return true;
		}
		out.Add("X6", VR_PASS, 0, "%u single steps from one actor sample to the next fit the velocity in the file, within %u cm and what one physics step and a change of the velocity add; longer ways are not added up", m_checked,
			uint32_t(m_limit < 1e6 ? m_limit * 100 + 0.5 : 1e8));
		return true;
	}

private:
	struct SStep { uint64_t t_us; double metres, off; };	// the way he went; how far that is from the way of the velocity

	void Frame(const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (h.seq != m_seq_frame) {
			m_seq_frame = h.seq;
			m_have_base = false;
		}
		if (type == FRAME_ANCHOR) {
			m_have_base = Decode(body, n, m_base);
			return;
		}
		SFrameRec r;
		if (type != FRAME_F || !m_have_base)
			return;
		if (!Decode(body, n, m_base, r)) {
			m_have_base = false;
			return;
		}
		Advance(m_base, r);
		++m_frames;
		const double delta = BitsFinite(r.ftime_delta) ? double(BitsFloat(r.ftime_delta)) : 0;
		// The engine gives 0 to 0.1 s; another value is not time that the physics may have run (X2 judges it).
		const SFrameAt x = { t, delta < 0 ? 0 : delta > 0.1 ? 0.1 : delta };
		if (!m_queue.Push(x, kMaxFrames))
			m_full = m_gap = true;
	}

	// Frames and cuts up to t.
	void Pass(uint64_t t)
	{
		for (; m_frame_at < m_queue.Count() && m_queue[m_frame_at].t_us <= t; ++m_frame_at) {
			m_last = m_queue[m_frame_at].delta;
			m_sum += m_last;
		}
		for (; m_cut_at < m_cuts.Count() && m_cuts[m_cut_at] <= t; ++m_cut_at)
			m_have_prev = false;
	}

	void Actor(uint64_t t, const SActorRec& a)
	{
		Pass(t);
		m_variables.Pass(t);
		++m_actors;
		const uint32_t flags = a.word[AW_FLAGS];
		if ((flags & (ACF_PRESENT | ACF_ALIVE | ACF_IN_HOLDER)) != (ACF_PRESENT | ACF_ALIVE) || m_gap) {
			m_have_prev = false;
			return;
		}
		if (m_have_prev && t >= m_prev_t && t - m_prev_t <= m_apart_us)
			Step(t, a);
		m_have_prev = true;
		m_prev = a;
		m_prev_t = t;
		m_prev_last = m_last;
		m_sum = 0;
	}

	double PhysicsStep() const
	{
		const double f = m_variables.Frequency();
		return m_variables.Lost() ? kLongestStep : !f ? kStepSeconds : f * kLongestStep > 1 ? 1 / f : kLongestStep;
	}

	void Step(uint64_t t, const SActorRec& a)
	{
		++m_checked;
		// The physics ran for the frames after the last sample up to this one, or for those one frame earlier.
		const double other = m_sum - m_last + m_prev_last;
		const double lo = m_sum < other ? m_sum : other, hi = m_sum < other ? other : m_sum;
		const double mean = (lo + hi) / 2, open = (hi - lo) / 2 + PhysicsStep();
		double off = 0, dv = 0, v0 = 0, v1 = 0, step = 0;
		for (int i = 0; i < 3; ++i) {
			const double p = double(BitsFloat(a.word[AW_POSITION + i])) - double(BitsFloat(m_prev.word[AW_POSITION + i]));
			const double u = BitsFloat(m_prev.word[AW_VELOCITY + i]), v = BitsFloat(a.word[AW_VELOCITY + i]);
			const double d = p - (u + v) / 2 * mean;
			step += p * p;
			off += d * d;
			dv += (v - u) * (v - u);
			v0 += u * u;
			v1 += v * v;
		}
		const double fastest = sqrt(v0 > v1 ? v0 : v1);
		if (sqrt(off) <= m_limit + sqrt(dv) / 2 * hi + fastest * open)
			return;
		if (m_bad < kMaxLines) {
			m_first[m_bad].t_us = t;
			m_first[m_bad].metres = sqrt(step);
			m_first[m_bad].off = sqrt(off);
		}
		++m_bad;
	}

	bool m_ready;
	double m_limit;
	uint64_t m_apart_us;
	CRulePhysicsVariables m_variables;
	uint32_t m_seq_frame;
	bool m_have_base;
	SFrameAnchor m_base = {};
	uint32_t m_seq_actor;
	bool m_have_actor;
	SActorRec m_actor = {};
	uint32_t m_epoch;
	bool m_gap;
	CVerifyArray<SFrameAt> m_queue;		// the frames and cuts of the open group
	CVerifyArray<uint64_t> m_cuts;
	uint32_t m_frame_at, m_cut_at;
	double m_sum, m_last;				// game time since the last sample; of the newest frame
	uint32_t m_frames;
	bool m_have_prev;
	SActorRec m_prev = {};
	uint64_t m_prev_t;
	double m_prev_last;					// game time of the newest frame at the last sample
	uint32_t m_actors, m_checked, m_bad;
	SStep m_first[kMaxLines] = {};		// the first ones
	bool m_full;
};

}	// namespace

IRule* MakeRuleX06() { return new (std::nothrow) CRuleX06; }

}	// namespace srmd
