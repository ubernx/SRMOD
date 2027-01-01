// X5 (F.6): the number of physics steps per frame against the step size and the time factor that the variable records
// name. The engine adds fTimeDelta x ph_timefactor to a rest and makes one step of 1 / ph_frequency seconds for every
// whole step in it (PHWorld.cpp FrameStep). The F record of a frame counts the steps since the frame before, which ran
// with the fTimeDelta of that frame. In units of steps: rest' = rest + x - steps, and an honest rest stays in [0, 1).
//
// The rest is in no record, so the rule carries the interval it can lie in. A frame after which no rest is left is a
// slip: the steps of the frames since the last slip fit no rest at all, so they came from another step size or factor.
// A step size wrong by one per cent slips about once a second at 100 steps per second. float and double replay differ
// by less than the widening of the interval per frame.
//
// Extra steps are honest: the engine steps the physics by itself when a box or a shell is activated (a crouch, a door,
// a body that becomes a ragdoll; PHActivationShape.cpp, PHMovementDynamicActivate.cpp), many at once in one frame. A
// frame with more steps than any rest allows starts the interval anew and counts only as "extra". The pass says how many steps those are above
// the time, and a window in which they are more than kExtraMost of the steps that the time gives is listed. Measured: 0.24 at most.
//
// The variables come from CRulePhysicsVariables (SrmRule.h).
//
// A finding: in a window of x5_window_s more than x5_window_slips slips, or more than x5_extra_share of at least x5_extra_frames
// frames with extra steps. Exempt, and a new start: frames of the lockstep branch (a fixed number of steps per frame), without a
// ready level, precache frames, an F that stands for several frames, lost records.
//
// The frames behind a load have a bound of their own: an F behind missing numbers, which has the steps of all of them, the first F of a new epoch,
// and those of the precache. A new epoch counts only with the QUICKLOAD or KERNEL that begins one, or a LOADSTEP. Without it the frame is compared as
// any other, and it is listed, but not beside lost records.
//
// Those frames, one behind the other, are one place. From any of its frames on the steps fit into the QPC stretch and kGapSeconds more; behind a
// LOADSTEP the counter begins at 0 with the new world. A paused frame gives the world no time. What is above that by more than kGapSteps is listed; in kGaps places of a
// take, or by more than kGapMost in one, it is a finding. Measured: 9 steps in all at most behind missing numbers in 160 places without a LOADSTEP,
// 0 behind one (678), and at most 14 more than the time in the frames of the precache.
//
// The differences between steps and time of all places are added up over the take, with their sign: the rest goes one way in one place and the other way in the next, so
// a step more in each of many places stays in the sum. A long frame without steps takes kGapRest at most from its place. Listed above kGapSum. Measured: 3 in a take at most.
//
// The second F is not among those: the world makes its first update in front of it and activates the boxes of everything that was loaded. Each
// body whose box finds no free place makes up to 150 steps (PHActivationShape.cpp: 10 attempts of 15), and nothing bounds the number of bodies.
// 470 steps in all were measured, and that is no limit. So its steps are listed above kGapSteps and are never a finding. A quickload makes this
// update in the first frame that is not paused, because the scheduler stands in a pause (GamePersistent.cpp OnFrame). When the player left the window
// in the load, that is a later frame. So all F up to the one behind the first frame that is not paused are taken together like the second one.

#include "SrmRule.h"

namespace srmd {

namespace {

const double kSlack = 1e-3, kWiden = 2e-6;	// in steps
const double kGapSeconds = 0.2, kGapSteps = 50, kGapMost = 500, kGapRest = 1, kGapSum = 300, kExtraMost = 0.5;
const uint32_t kGaps = 3;

const uint32_t kExempt = FRF_PRECACHE | FRF_DRIVEN_BRANCH | FRF_TIMERS_DRIVEN;

class CRuleX05 : public IRule
{
public:
	CRuleX05()
		: m_ready(false), m_window_us(0), m_slip_limit(0), m_extra_share(0), m_extra_frames(0), m_seq(~0u),
		m_have_base(false), m_epoch(~0u), m_new_epoch(false), m_prev_known(false), m_prev_frame(0), m_prev_flags(0), m_lo(0), m_hi(1), m_frames(0), m_checked(0), m_steps(0), m_extra(0), m_any(false), m_window(~0ull),
		m_win_checked(0), m_win_slips(0), m_win_extra(0), m_win_steps(0), m_win_want(0), m_bad_windows(0), m_first_bad(0),
		m_first_rate(0), m_loads(0), m_frequency(0), m_rate(0), m_more(0), m_place(0), m_least(-kGapRest), m_sum(0), m_places(0), m_second(false), m_second_more(0), m_second_told(false), m_gap_told(false), m_gaps(), m_seconds(),
		m_no_load(), m_group_no_load(), m_last_epoch(0), m_load_records(0), m_unread(0), m_dropped_before(false), m_extra_steps(0), m_win_more(0), m_much()
	{
	}

	uint64_t Streams() const override
	{
		return (uint64_t(1) << BT_DICT) | (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_FRAME);
	}

	// DICT, EVT, FRAME: the changes of a group are known before its frames.
	void Record(const STakeFacts& f, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (!m_ready) {
			m_ready = true;
			const int64_t w = f.policy->LimitMicro("x5_window_s", 10000000), s = f.policy->LimitMicro("x5_window_slips", 10000000);
			m_window_us = w > 0 ? uint64_t(w) : 10000000;
			m_slip_limit = s > 0 ? uint32_t(s / 1000000) : 0;
			const int64_t share = f.policy->LimitMicro("x5_extra_share", 500000), frames = f.policy->LimitMicro("x5_extra_frames", 20000000);
			m_extra_share = share > 0 ? double(share) * 1e-6 : 0;
			m_extra_frames = frames > 0 ? uint32_t(frames / 1000000) : 0;
			m_frequency = f.has_clock ? f.clock.qpc_frequency : 0;
		}
		if (h.type == BT_DICT || h.type == BT_EVT) {
			m_variables.Record(h.type, t, type, body, n);
			SEvtKernel k;
			if (h.type == BT_EVT && (type == EVT_QUICKLOAD || (type == EVT_KERNEL && Decode(body, n, k) && k.kind != KERNEL_QUIT)))
				++m_load_records;
			return;
		}
		if (m_epoch == ~0u)
			m_last_epoch = h.epoch;
		if (h.epoch != m_epoch) {
			m_epoch = h.epoch;
			m_new_epoch = true;
		}
		if (h.seq != m_seq) {
			m_seq = h.seq;
			m_have_base = false;
		}
		if (type == FRAME_ANCHOR) {
			m_have_base = Decode(body, n, m_base);
			return;
		}
		if (type == FRAME_LOADSTEP)
			++m_loads;
		SFrameRec r;
		if (type != FRAME_F || !m_have_base)
			return;
		if (!Decode(body, n, m_base, r)) {
			m_have_base = false;
			return;
		}
		Frame(t, r);
		Advance(m_base, r);
	}

	// The records of the group, or of the one before it, can be among the lost ones.
	void Seal(const STakeFacts& f, const SSealPayload& s) override
	{
		const bool lost = s.dropped || f.bad_blocks != m_unread;
		m_unread = f.bad_blocks;
		if (m_group_no_load.count && !lost && !m_dropped_before) {
			if (!m_no_load.count)
				m_no_load.at = m_group_no_load.at;
			m_no_load.count += m_group_no_load.count;
		}
		m_group_no_load.count = 0;
		m_dropped_before = lost;
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		CloseWindow();
		m_variables.Told("X5", out);
		if (m_variables.Full())
			out.Add("X5", VR_UNKNOWN, 0, "too many changes of ph_frequency or ph_timefactor; some were not used");
		if (!m_frames) {
			out.Add("X5", VR_UNKNOWN, 0, "no frame records");
			return true;
		}
		if (!m_any) {
			out.Add("X5", VR_UNKNOWN, 0, "the frames count no physics steps");
			return true;
		}
		if (!m_checked) {
			out.Add("X5", VR_UNKNOWN, 0, "%u frames, none with known variables outside loads and lockstep", m_frames);
			return true;
		}
		const bool finding = (m_gaps.count >= kGaps || m_gaps.most > kGapMost) && !(f.features & kRuleWorldTools);
		if (m_gaps.count)
			Told(out, finding ? VR_FINDING : VR_LISTED, m_gaps, "behind loads or missing frames in %u places are more physics steps than their time allows, up to %u more, first at %s");
		if (m_sum > kGapSum)
			out.Add("X5", VR_LISTED, 0, "%u places behind loads or missing frames have %u physics steps more than their time gives, all together", m_places, Whole(m_sum));
		if (m_seconds.count)
			Told(out, VR_LISTED, m_seconds, "the second frame behind %u loads has more physics steps than its time allows, up to %u more, first at %s");
		if (m_no_load.count) {
			char a[32];
			FormatDemoTime(m_no_load.at, true, a, sizeof(a));
			out.Add("X5", VR_LISTED, m_no_load.at, "%u times an epoch begins, and no record of a load is there for it, first at %s", m_no_load.count, a);
		}
		if (m_much.count) {
			char a[32];
			FormatDemoTime(m_much.at, true, a, sizeof(a));
			out.Add("X5", VR_LISTED, m_much.at, "extra physics steps in %u windows of %u s, up to %u per cent of those that the time gives, first at %s", m_much.count,
				uint32_t(m_window_us / 1000000), Whole(m_much.most * 100), a);
		}
		if (finding && !m_bad_windows)
			return true;
		if (m_bad_windows) {
			char a[32];
			FormatDemoTime(m_first_bad, true, a, sizeof(a));
			const bool tools = (f.features & kRuleWorldTools) != 0;
			out.Add("X5", tools ? VR_PASS : VR_FINDING, m_first_bad,
				"physics steps do not fit ph_frequency and ph_timefactor in %u windows of %u s, first at %s (%u per cent of the steps)%s",
				m_bad_windows, uint32_t(m_window_us / 1000000), a, m_first_rate, tools ? "; the TAS mark names tools that step the world" : "");
			return true;
		}
		out.Add("X5", VR_PASS, 0, "%llu physics steps in %u frames fit ph_frequency and ph_timefactor, but for %u frames with extra steps, %llu more than their time gives",
			(unsigned long long)m_steps, m_checked, m_extra, (unsigned long long)(m_extra_steps + 0.5));
		return true;
	}

private:
	// Something that is above its time in some places: how many, the first one, and the largest.
	struct SPlaces
	{
		uint32_t count;
		uint64_t at;
		double most;
		void Add(uint64_t t, double by)
		{
			if (!count++)
				at = t;
			More(by);
		}
		void More(double by) { if (by > most) most = by; }
	};

	static uint32_t Whole(double v) { return v < 1e9 ? uint32_t(v + 0.5) : 1000000000; }

	static void Told(CRuleOut& out, int result, const SPlaces& p, const char* text)
	{
		char a[32];
		FormatDemoTime(p.at, true, a, sizeof(a));
		out.Add("X5", result, p.at, text, p.count, p.most < 1e9 ? uint32_t(p.most) : 1000000000, a);
	}

	void Start()
	{
		m_lo = 0;
		m_hi = 1;
	}

	void Frame(uint64_t t, const SFrameRec& r)
	{
		++m_frames;
		if (r.steps)
			m_any = true;
		const bool changed = m_variables.Pass(t);
		const double frequency = m_variables.Frequency(), factor = m_variables.Factor();
		// The steps of this record ran in the frame before, which the base describes when it is the record before.
		const bool before = m_prev_known && m_base.frame == m_prev_frame;
		if (m_new_epoch) {
			const uint32_t epochs = m_epoch - m_last_epoch;
			if (m_prev_known && !m_loads && !m_load_records) {
				if (!m_group_no_load.count++)
					m_group_no_load.at = t;
				m_new_epoch = false;
			}
			// Those behind this frame are read already.
			m_load_records -= m_load_records < epochs ? m_load_records : epochs;
			m_last_epoch = m_epoch;
		}
		const bool known = before && !m_new_epoch && r.frame - m_base.frame == 1;
		const uint32_t flags = m_prev_flags | r.flags, both = m_prev_flags & r.flags;
		if (before)
			Gap(t, r, m_loads != 0, frequency * factor);
		m_new_epoch = false;
		m_loads = 0;
		m_rate = frequency * factor;
		m_prev_known = true;
		m_prev_frame = r.frame;
		m_prev_flags = r.flags;
		// A change is seen by the scan of a frame and came at an unknown place before it.
		if (!known || (flags & kExempt) || !(both & FRF_LEVEL_READY) || !frequency || !factor || changed
			|| !BitsFinite(m_base.ftime_delta)) {
			Start();
			return;
		}
		const double x = double(BitsFloat(m_base.ftime_delta)) * factor * frequency;
		const uint32_t d = r.steps - m_base.steps;
		if (x < 0 || x > 1e6) {
			Start();
			return;
		}
		if (x == 0 && !d)
			return;		// a pause: the rest stays
		const uint64_t window = t / m_window_us;
		if (window != m_window) {
			CloseWindow();
			m_window = window;
		}
		++m_checked;
		++m_win_checked;
		m_steps += d;
		m_win_steps += d;
		m_win_want += x;
		if (double(d) > double(uint64_t(x)) + 1) {
			++m_extra;
			++m_win_extra;
			m_extra_steps += double(d) - x;
			m_win_more += double(d) - x;
			Start();
			return;
		}
		m_lo += x - double(d) - kWiden;
		m_hi += x - double(d) + kWiden;
		if (m_lo < -kSlack)
			m_lo = -kSlack;
		if (m_hi > 1 + kSlack)
			m_hi = 1 + kSlack;
		if (m_lo > m_hi) {
			++m_win_slips;
			Start();
		}
	}

	// The frames behind a load. rate: steps in a second now; before this frame the variables may have had other values.
	void Gap(uint64_t t, const SFrameRec& r, bool load, double rate)
	{
		const bool begins = load || m_new_epoch || r.frame - m_base.frame != 1;
		if (begins || !(m_prev_flags & FRF_PRECACHE)) {
			m_more = m_place = m_second_more = 0;
			m_least = -kGapRest;
			m_gap_told = m_second_told = m_in_place = false;
		}
		const bool second = m_second && !begins, stood = !begins && (m_prev_flags & FRF_PAUSED);
		m_second = begins || (m_second && stood);
		// The steps of the last frame of the precache stand in the F behind it.
		if (!begins && !((r.flags | m_prev_flags) & FRF_PRECACHE))
			return;
		if (!m_frequency || !(rate > 0) || !(r.flags & FRF_LEVEL_READY) || ((r.flags | m_prev_flags) & (FRF_DRIVEN_BRANCH | FRF_TIMERS_DRIVEN)))
			return;
		double spare = 0, exact = double(r.steps);
		if (load)
			m_more = exact;
		else {
			if (!(m_prev_flags & FRF_LEVEL_READY))
				return;		// X2
			const double fast = rate > m_rate ? rate : m_rate;
			spare = kGapSeconds * fast;
			const double steps = double(int32_t(r.steps - m_base.steps));
			const double by = stood ? steps : steps - double(int64_t(r.qpc - m_base.qpc)) / double(m_frequency) * fast;
			if (second) {
				m_second_more = m_second_more + by > 0 ? m_second_more + by : 0;
				if (m_second_more - spare > kGapSteps) {
					if (m_second_told)
						m_seconds.More(m_second_more - spare);
					else
						m_seconds.Add(t, m_second_more - spare);
					m_second_told = true;
				}
				return;
			}
			// With all numbers there the time is that of the frame before, as for the other frames. X2 bounds it.
			exact = begins || !BitsFinite(m_base.ftime_delta) ? by : steps - double(BitsFloat(m_base.ftime_delta)) * fast;
			m_more += by;
			// A long frame without steps does not pay for the ones behind it.
			if (m_more < 0)
				m_more = 0;
		}
		m_places += !m_in_place;
		m_in_place = true;
		const double was = m_place;
		m_place = m_place + exact > m_least ? m_place + exact : m_least;
		if (m_place - kGapRest > m_least)
			m_least = m_place - kGapRest;
		m_sum += m_place - was;
		const double more = m_more - spare;
		if (more <= kGapSteps)
			return;
		if (m_gap_told)
			m_gaps.More(more);
		else
			m_gaps.Add(t, more);
		m_gap_told = true;
	}

	void CloseWindow()
	{
		if (m_win_slips > m_slip_limit || (m_win_checked >= m_extra_frames && m_win_extra > m_extra_share * m_win_checked)) {
			if (!m_bad_windows++) {
				m_first_bad = m_window * m_window_us;
				const double rate = m_win_want > 0 ? double(m_win_steps) / m_win_want * 100 + 0.5 : 0;
				m_first_rate = rate < 1e9 ? uint32_t(rate) : 1000000000;
			}
		}
		if (m_win_checked >= m_extra_frames && m_win_more > kExtraMost * m_win_want)
			m_much.Add(m_window * m_window_us, m_win_want > 0 ? m_win_more / m_win_want : 1);
		m_win_more = 0;
		m_win_checked = m_win_slips = m_win_extra = 0;
		m_win_steps = 0;
		m_win_want = 0;
	}

	CRulePhysicsVariables m_variables;
	uint32_t m_loads;			// LOADSTEP records since the last F
	uint64_t m_frequency;		// of QPC
	double m_rate;				// steps in a second at the last F
	double m_more;				// steps above the time of the frames behind this load
	double m_place, m_least;	// the same with its sign, and how low it may go
	double m_sum;				// of m_place over all places
	uint32_t m_places;
	bool m_in_place = false;	// this one is counted
	bool m_second;				// the next F is the second one behind the load, or all frames behind the first one were paused
	double m_second_more;		// steps above the time in those
	bool m_second_told;
	bool m_gap_told;			// this load is one of m_gaps
	SPlaces m_gaps, m_seconds;	// loads with more steps than their time allows, without the second F, and in it alone
	SPlaces m_no_load, m_group_no_load;	// epochs without a record of a load, in the take and in the open group
	uint32_t m_last_epoch;		// of the last F
	uint32_t m_load_records;	// that begin an epoch, and no F of it was there yet
	uint32_t m_unread;			// blocks that could not be read up to the last seal
	bool m_dropped_before;		// the group before lost records, or a block of it cannot be read
	double m_extra_steps, m_win_more;	// what the frames with extra steps have above their time, in the take and in the window
	SPlaces m_much;				// windows with many of them, as a part of the steps that the time gives
	bool m_ready;
	uint64_t m_window_us;
	uint32_t m_slip_limit;
	double m_extra_share;
	uint32_t m_extra_frames;
	uint32_t m_seq;
	bool m_have_base;
	SFrameAnchor m_base = {};
	uint32_t m_epoch;
	bool m_new_epoch;			// it began behind the last F
	bool m_prev_known;
	uint32_t m_prev_frame, m_prev_flags;
	double m_lo, m_hi;					// the rest, in steps
	uint32_t m_frames, m_checked;
	uint64_t m_steps;
	uint32_t m_extra;
	bool m_any;
	uint64_t m_window;
	uint32_t m_win_checked, m_win_slips, m_win_extra;
	uint64_t m_win_steps;
	double m_win_want;
	uint32_t m_bad_windows;
	uint64_t m_first_bad;
	uint32_t m_first_rate;
};

}	// namespace

IRule* MakeRuleX05() { return new (std::nothrow) CRuleX05; }

}	// namespace srmd
