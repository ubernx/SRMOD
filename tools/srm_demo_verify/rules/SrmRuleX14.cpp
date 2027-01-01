// X14 (F.6): the game time of the environment (ENV WEATHER, ten times a second) runs at the factor that stands beside it.
//
// In single player the sky has no clock of its own: game_cl_Single::GetEnvironmentGameTime is the client's game time
// (game_cl_single.h), which follows the clock of ALife at ALife's factor, and WEATHER takes time and factor from that one
// object (Level.cpp OnFrame). So a new factor, from the key "time_accel", from "time_factor_single" or from a script, comes
// with a new rate, in the same sample. The second clock of the server game, which "start_time_single" and "sv_setenvtime"
// write, is sent to the client and not read there.
//
// The time is compared with dwTimeGlobal (the F record before a sample). A sample is as late as it is read in its frame, and
// the client takes the server's time one frame late (Level.cpp tas_on_clock_jump): it may be ahead by the length of its
// frame and behind by the length of the frame before. Both are given to it, and beside a frame longer than x14_frame_ms a
// sample is not used at all. A stretch of x14_window_s is judged by its two ends, the first and the last x14_ends samples:
// the lead of the game time over factor x dwTimeGlobal may grow or shrink from one end to the other by x14_ratio of the
// stretch and x14_slack_ms of clock time. So a single sample that is off makes no finding. What is left when a stretch
// breaks off is judged too, from x14_least_s on.
//
// Findings: another rate than the factor; the time jumps in x14_jumps or more pairs of samples within x14_jump_window_s;
// WEATHER names a new factor within an epoch that holds for x14_hold_ms and that no TIMEFACTOR and no STATE record names,
// while the take shows that those records are written. The factor an epoch begins with comes from the save.
// Listed: a factor other than the game's own (x14_usual_factor), with the record that names it; single jumps of the clock.
//
// A new start: another epoch, lost records, another factor, a clock that ran backwards, samples more than x14_apart_ms
// apart, and the frames that X2 leaves out, but not pauses: both clocks stand still there. Behind a load, in the precache
// frames, the game time jumps by up to 40 s until the client has the time of the save. The time is one of day: differences are
// taken without whole days.
//
// A copy is no sample. A key group writes the last WEATHER again, and that record can be old: the world streams were
// switched off in the take, or the sample was beside a long frame. The recorder drops a sample that equals the record before
// it, so an equal record is always a copy. It counts only when the weather was sampled again since, with the same result:
// the first world tick (FRF_WORLD_TICK) of another slot came (dwTimeGlobal / kSampleMs), in a frame whose dwTimeGlobal is
// kSampleMs or more past that of the record, and which is not behind a long frame itself. That is how a clock that stands
// looks. Other world ticks prove nothing: the later ones of a slot sample no weather, and the sample behind a long frame can
// be as late as to equal the one before it.

#include "SrmRule.h"
#include "../../../xr_3da/srm_demo/format/SrmRecordsWorld.h"

namespace srmd {

namespace {

enum { kMaxFrames = 1u << 17, kFactors = 64, kMaxLines = 3, kMaxEnds = 16 };
const double kDay = 86400000;
const int32_t kSampleMs = 100;	// the recorder samples the weather at the first world tick of each 100 ms of dwTimeGlobal
const double kGrain = 100;		// ms of game time: the record holds it as float seconds of the day

const uint32_t kApart = FRF_PRECACHE | FRF_TIMERS_DRIVEN | FRF_CONSTANT_FPS | FRF_DRIVEN_BRANCH;

// before_us: length of the frame before; tick: that one had a world tick.
struct SFrameAt { uint64_t t_us, before_us; uint32_t time_global; bool apart, tick; };
struct SSpan { double lo, hi, at; };

// Who named a factor.
enum ENamed : uint8_t { NAMED_COMMAND, NAMED_STATE, NAMED_SAVE };
struct SNamed { double factor; uint64_t t_us; uint8_t by; };

bool SameFactor(double a, double b) { return RuleAbs(a - b) <= 1e-4 * (RuleAbs(a) + RuleAbs(b)); }

class CRuleX14 : public IRule
{
public:
	uint64_t Streams() const override
	{
		return (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_FRAME) | (uint64_t(1) << BT_ENV);
	}

	// EVT, FRAME, ENV: the clock and the named factors of the group are known when a sample comes.
	void Record(const STakeFacts& f, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (!m_ready)
			Ready(f);
		if (h.flags & BF_GAP)
			m_gap = true;
		if (h.epoch != m_epoch) {
			m_epoch = h.epoch;
			Break();
			m_have_frame = false;
			m_have_last = false;		// the recorder forgets it too
			m_first = true;
		}
		if (h.type == BT_EVT) {
			SEvtTimeFactor tf;
			SEvtState s;
			if (type == EVT_GAP) {
				m_gap = true;
			} else if (type == EVT_TIMEFACTOR && Decode(body, n, tf)) {
				Name(tf.factor, t, NAMED_COMMAND);
				m_written = true;
			} else if (type == EVT_STATE && Decode(body, n, s)) {
				// 1 is also what STATE says before any factor was set.
				Name(s.time_factor, t, NAMED_STATE);
				m_written = m_written || s.time_factor != 1;
			}
		} else if (h.type == BT_FRAME) {
			Frame(h, t, type, body, n);
		} else if (type == ENV_WEATHER) {
			SEnvWeather w;
			if (Decode(body, n, w))
				Weather(t, w);
		}
	}

	void Seal(const STakeFacts&, const SSealPayload&) override
	{
		Clock(~0ull);
		m_queue.Truncate(0);
		m_frame_at = 0;
		if (m_gap)
			Break();
		m_gap = false;
	}

	bool Finish(const STakeFacts&, CRuleOut& out) override
	{
		Break();
		if (m_full)
			out.Add("X14", VR_UNKNOWN, 0, "too many frame records; some were not looked at");
		if (!m_samples) {
			out.Add("X14", VR_UNKNOWN, 0, "no weather records");
			return true;
		}
		char a[32], b[32], c[32];
		bool finding = false;
		for (uint32_t i = 0; i < m_other && i < kMaxLines; ++i) {
			const SOther& o = m_others[i];
			const SNamed* const n = Find(o.factor);
			RuleTenths(o.factor, a, sizeof(a));
			FormatDemoTime(o.t_us, true, b, sizeof(b));
			FormatDemoTime(n ? n->t_us : 0, true, c, sizeof(c));
			out.Add("X14", VR_LISTED, o.t_us, "time factor %s at %s, named by %s%s", a, b, !n ? "no record" : n->by == NAMED_COMMAND
				? "the TIMEFACTOR record at " : n->by == NAMED_STATE ? "the STATE record at " : "the start of the level at ", n ? c : "");
		}
		if (m_other > kMaxLines)
			out.Add("X14", VR_LISTED, 0, "other time factors: %u more", m_other - kMaxLines);
		if (m_bad) {
			RuleTenths(m_bad_rate, a, sizeof(a));
			RuleTenths(m_bad_factor, b, sizeof(b));
			FormatDemoTime(m_bad_at, true, c, sizeof(c));
			out.Add("X14", VR_FINDING, m_bad_at, "game time runs at factor %s where the take names %s, from %s (stretches: %u)", a, b, c, m_bad);
			finding = true;
		}
		if (m_jump_bad) {
			FormatDemoTime(m_jump_at, true, c, sizeof(c));
			out.Add("X14", VR_FINDING, m_jump_at, "game time does not follow its factor: %u jumps, first at %s", m_jumps, c);
			finding = true;
		} else if (m_jumps) {
			FormatDemoTime(m_jump_at, true, c, sizeof(c));
			out.Add("X14", VR_LISTED, m_jump_at, "the game clock was set: %u, first at %s", m_jumps, c);
		}
		if (m_unnamed) {
			RuleTenths(m_unnamed_factor, b, sizeof(b));
			FormatDemoTime(m_unnamed_at, true, c, sizeof(c));
			out.Add("X14", VR_FINDING, m_unnamed_at, "game time factor %s at %s that no record sets", b, c);
			finding = true;
		}
		if (finding)
			return true;
		if (!m_judged)
			out.Add("X14", VR_UNKNOWN, 0, "weather records: %u, not enough of them in a row to compare", m_samples);
		else
			out.Add("X14", VR_PASS, 0, "%u samples of the game time run at the factor they name", m_judged);
		return true;
	}

private:
	struct SOther { double factor; uint64_t t_us; };

	void Ready(const STakeFacts& f)
	{
		m_ready = true;
		const auto limit = [&](const char* name, int64_t builtin) {
			const int64_t v = f.policy->LimitMicro(name, builtin);
			return v > 0 ? double(v) * 1e-6 : 0;
		};
		m_ratio = limit("x14_ratio", 20000);
		if (m_ratio > 0.5)
			m_ratio = 0.5;
		m_slack = limit("x14_slack_ms", 500000000);
		m_window_ms = limit("x14_window_s", 60000000) * 1000;
		m_jump_ms = limit("x14_jump_ms", 1000000000);
		m_jump_window_ms = limit("x14_jump_window_s", 10000000) * 1000;
		m_jump_limit = limit("x14_jumps", 3000000);
		m_hold_ms = limit("x14_hold_ms", 1000000000);
		m_frame_ms = limit("x14_frame_ms", 250000000);
		m_apart_ms = limit("x14_apart_ms", 10000000000);
		m_least_ms = limit("x14_least_s", 5000000) * 1000;
		m_usual = limit("x14_usual_factor", 10000000);
		const double ends = limit("x14_ends", 10000000);
		m_ends = ends < 1 ? 1 : ends > kMaxEnds ? uint32_t(kMaxEnds) : uint32_t(ends);
	}

	void Frame(const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (h.seq != m_seq) {
			m_seq = h.seq;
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
		const bool apart = (r.flags & kApart) || !(r.flags & FRF_LEVEL_READY) || r.frame - m_base.frame != 1;
		Advance(m_base, r);
		const SFrameAt x = { t, t > m_pushed_us ? t - m_pushed_us : 0, r.time_global, apart, (r.flags & FRF_WORLD_TICK) != 0 };
		m_pushed_us = t;
		if (!m_queue.Push(x, kMaxFrames))
			m_full = m_gap = true;		// the rest of the group is not compared
	}

	// Beside a frame of this length a sample says nothing.
	bool Long(uint64_t us) const { return double(us) / 1000 > m_frame_ms; }

	// The recorder samples the weather once in each of these.
	uint32_t Slot() const { return m_frame.time_global / uint32_t(kSampleMs); }

	void Clock(uint64_t t)
	{
		for (; m_frame_at < m_queue.Count() && m_queue[m_frame_at].t_us <= t; ++m_frame_at) {
			const SFrameAt& next = m_queue[m_frame_at];
			if (next.tick && Slot() != m_slot) {
				m_slot = Slot();
				if (int32_t(m_frame.time_global - m_last_clock) >= kSampleMs && !Long(m_frame.before_us))
					m_sampled_again = true;
			}
			m_frame = next;
			m_have_frame = !m_frame.apart;
			if (m_frame.apart)
				Break();
		}
	}

	void Name(double factor, uint64_t t, uint8_t by)
	{
		if (Find(factor))
			return;
		const SNamed x = { factor, t, by };
		if (m_factors < kFactors)
			m_factor[m_factors] = x;
		if (m_factors <= kFactors)
			++m_factors;
	}
	const SNamed* Find(double factor) const
	{
		for (uint32_t i = 0; i < m_factors && i < kFactors; ++i)
			if (SameFactor(m_factor[i].factor, factor))
				return &m_factor[i];
		return 0;
	}
	// More different factors than the table holds: every one counts as named.
	bool Known(double factor) const { return m_factors > kFactors || Find(factor); }

	// Both ends of the stretch, against each other.
	void Judge()
	{
		if (m_time <= 0 || m_time < m_least_ms || m_count < 2 * m_ends)
			return;
		SSpan last = m_ring[(m_count - 1) % kMaxEnds];
		for (uint32_t i = 2; i <= m_ends; ++i)
			Widen(last, m_ring[(m_count - i) % kMaxEnds]);
		last.at = (m_ring[(m_count - m_ends) % kMaxEnds].at + m_time) / 2;
		m_judged += m_count - m_carried;
		const double tolerance = m_factor_run * (m_ratio * m_time + m_slack) + kGrain;
		if (last.lo - m_begin.hi <= tolerance && m_begin.lo - last.hi <= tolerance)
			return;
		if (!m_bad++) {
			m_bad_at = m_begin_at;
			m_bad_factor = m_factor_run;
			m_bad_rate = m_factor_run + ((last.lo + last.hi) - (m_begin.lo + m_begin.hi)) / 2 / (last.at - m_begin.at);
		}
	}

	void Break()
	{
		if (m_have_prev)
			Judge();
		m_have_prev = false;
	}

	static void Widen(SSpan& a, const SSpan& b)
	{
		if (b.lo < a.lo)
			a.lo = b.lo;
		if (b.hi > a.hi)
			a.hi = b.hi;
	}

	// A sample of the stretch: where the lead of the game time lies, when this one may be ahead and behind by so much.
	void Point(double ahead, double behind)
	{
		const SSpan x = { m_lead - ahead, m_lead + behind, m_time };
		if (!m_count)
			m_begin = x;
		else if (m_count < m_ends)
			Widen(m_begin, x);
		if (m_count + 1 == m_ends)
			m_begin.at = m_time / 2;
		m_ring[m_count++ % kMaxEnds] = x;
	}

	// The end of a full stretch is the beginning of the next one.
	void Next(uint64_t t)
	{
		SSpan ends[kMaxEnds];
		for (uint32_t i = 0; i < m_ends; ++i)
			ends[i] = m_ring[(m_count - m_ends + i) % kMaxEnds];
		m_count = m_carried = m_ends;
		m_begin = ends[0];
		for (uint32_t i = 0; i < m_ends; ++i) {
			ends[i].at -= m_time;
			m_ring[i] = ends[i];
			Widen(m_begin, ends[i]);
		}
		m_begin.at = ends[0].at / 2;
		m_begin_at = t;
		m_time = 0;
	}

	// True: a key group's copy of the record before it, and nothing says that its values still held.
	bool OldCopy(const SEnvWeather& w)
	{
		if (m_have_last && !memcmp(&w, &m_last, sizeof(w)))
			return !m_sampled_again;
		m_have_last = true;
		m_last = w;
		m_last_clock = m_frame.time_global;
		m_slot = Slot();
		m_sampled_again = false;
		return false;
	}

	void Weather(uint64_t t, const SEnvWeather& w)
	{
		++m_samples;
		Clock(t);
		const bool old = OldCopy(w);
		if (m_gap) {
			Break();
			return;
		}
		if (!m_have_frame || old)
			return;
		// The length of its own frame stands in the next F. When that one is in the next group, the time of the record must
		// do: the world tick writes it behind the reading of the clock, in the same frame.
		uint64_t own = t - m_frame.t_us;
		if (m_frame_at < m_queue.Count() && m_queue[m_frame_at].t_us - m_frame.t_us > own)
			own = m_queue[m_frame_at].t_us - m_frame.t_us;
		if (Long(own) || Long(m_frame.before_us))
			return;
		const double own_ms = double(own) / 1000, before_ms = double(m_frame.before_us) / 1000;
		const uint32_t clock = m_frame.time_global;
		const double factor = w.time_factor, ahead = factor * own_ms, behind = factor * before_ms;
		Factor(t, clock, factor);
		const double time = double(clock - m_prev_clock), expected = factor * time;
		bool start = !m_have_prev || clock < m_prev_clock || time > m_apart_ms || !SameFactor(factor, m_factor_run)
			|| expected >= kDay / 2;		// a clock that runs through days between two samples
		double lead = 0;
		if (!start) {
			lead = (double(w.game_time) - double(m_prev_time)) * 1000 - expected;
			if (lead < -kDay / 2)
				lead += kDay;
			else if (lead > kDay / 2)
				lead -= kDay;
			const double jump = m_jump_ms * (1 + factor);
			if (lead > jump + ahead + m_prev_behind || -lead > jump + behind + m_prev_ahead) {
				start = true;
				Jump(t, clock);
			}
		}
		m_prev_time = w.game_time;
		m_prev_clock = clock;
		m_prev_ahead = ahead;
		m_prev_behind = behind;
		if (start) {
			Break();
			m_have_prev = true;
			m_factor_run = factor;
			m_begin_at = t;
			m_lead = m_time = 0;
			m_count = m_carried = 0;
		} else {
			m_lead += lead;
			m_time += time;
		}
		Point(ahead, behind);
		if (m_time >= m_window_ms && m_count >= 2 * m_ends) {
			Judge();
			Next(t);
		}
	}

	void Jump(uint64_t t, uint32_t clock)
	{
		if (!m_jumps++)
			m_jump_at = t;
		m_jump_run = m_jump_run && clock - m_jump_clock <= m_jump_window_ms ? m_jump_run + 1 : 1;
		if (m_jump_run == 1)
			m_jump_clock = clock;
		if (m_jump_run >= m_jump_limit)
			m_jump_bad = true;
	}

	// The factor that WEATHER names.
	void Factor(uint64_t t, uint32_t clock, double factor)
	{
		if (m_first) {
			m_first = false;
			Name(factor, t, NAMED_SAVE);
		}
		if (!m_have_factor || !SameFactor(factor, m_factor_now) || clock < m_factor_clock) {
			m_have_factor = true;
			m_factor_now = factor;
			m_factor_clock = clock;
			m_factor_at = t;
			m_unnamed_said = false;
			if (!SameFactor(factor, m_usual))
				Other(factor, t);
		}
		if (clock - m_factor_clock < m_hold_ms)
			return;
		if (m_written && !m_unnamed_said && !Known(factor)) {
			m_unnamed_said = true;
			if (!m_unnamed++) {
				m_unnamed_at = m_factor_at;
				m_unnamed_factor = factor;
			}
		}
	}

	void Other(double factor, uint64_t t)
	{
		for (uint32_t i = 0; i < m_other && i < kMaxLines; ++i)
			if (SameFactor(m_others[i].factor, factor))
				return;
		const SOther o = { factor, t };
		if (m_other < kMaxLines)
			m_others[m_other] = o;
		++m_other;
	}

	bool m_ready = false;
	double m_ratio = 0, m_slack = 0, m_window_ms = 0, m_jump_ms = 0, m_jump_window_ms = 0, m_jump_limit = 0, m_hold_ms = 0;
	double m_frame_ms = 0, m_apart_ms = 0, m_least_ms = 0, m_usual = 0;
	uint32_t m_ends = 1;
	uint32_t m_seq = ~0u;
	bool m_have_base = false;
	SFrameAnchor m_base = {};
	uint32_t m_epoch = ~0u;
	bool m_gap = false;
	CVerifyArray<SFrameAt> m_queue;		// the frames of the open group
	uint32_t m_frame_at = 0;
	uint64_t m_pushed_us = 0;			// the time of the last one that came in
	bool m_have_frame = false;			// m_frame is one whose samples are judged
	SFrameAt m_frame = {};				// the newest frame before the sample
	bool m_have_last = false;			// the last WEATHER of the epoch that was no copy, used or not
	SEnvWeather m_last = {};
	uint32_t m_last_clock = 0;			// dwTimeGlobal of its frame
	uint32_t m_slot = ~0u;				// of the last tick that sampled the weather
	bool m_sampled_again = false;		// a later world tick took the same values
	SNamed m_factor[kFactors] = {};		// the factors that records named, each with the first one
	uint32_t m_factors = 0;
	bool m_written = false;				// TIMEFACTOR records are made
	bool m_first = true;				// the next WEATHER is the first of its epoch
	bool m_have_factor = false;
	double m_factor_now = 0;			// the factor of the newest WEATHER, since when
	uint32_t m_factor_clock = 0;
	uint64_t m_factor_at = 0;
	bool m_unnamed_said = false;
	SOther m_others[kMaxLines] = {};
	uint32_t m_other = 0;
	// The stretch, in ms. The lead of the game time over factor x dwTimeGlobal counts from its first sample.
	bool m_have_prev = false;
	double m_prev_time = 0;				// the sample before: its game time (s), dwTimeGlobal, and how far it may be off
	uint32_t m_prev_clock = 0;
	double m_prev_ahead = 0, m_prev_behind = 0;
	double m_factor_run = 0, m_lead = 0, m_time = 0;
	uint64_t m_begin_at = 0;
	SSpan m_begin = {}, m_ring[kMaxEnds] = {};	// the first samples, at their middle time, and the newest ones
	uint32_t m_count = 0, m_carried = 0;		// samples, and how many of them the stretch before has counted
	uint32_t m_samples = 0, m_judged = 0;
	uint32_t m_bad = 0;
	uint64_t m_bad_at = 0;
	double m_bad_rate = 0, m_bad_factor = 0;
	uint32_t m_jumps = 0;
	uint64_t m_jump_at = 0;
	uint32_t m_jump_run = 0, m_jump_clock = 0;
	bool m_jump_bad = false;
	uint32_t m_unnamed = 0;
	uint64_t m_unnamed_at = 0;
	double m_unnamed_factor = 0;
	bool m_full = false;
};

}	// namespace

IRule* MakeRuleX14() { return new (std::nothrow) CRuleX14; }

}	// namespace srmd
