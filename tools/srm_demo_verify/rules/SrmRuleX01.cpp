// X1 (F.6): the clocks of every seal agree. The writer reads eight clocks at each signing (E.8). A speed hack that
// hooks one time function moves that clock against the others; one that hooks all of them through the API still
// leaves rdtsc and the two times read from the shared kernel page, which no API call returns.
//
// Pairs inside {QPC, rdtsc, GetTickCount64, timeGetTime, unbiased interrupt time, interrupt time}: a least-squares
// line of one clock against the other, over each stretch between sleeps and over windows of 60 s of it. A pair of
// clocks with known units must have the slope 1; rdtsc has no known rate, so its pairs only must not change their
// slope between windows. A residual is the distance of a sample from its stretch's line. System time (slots 4 and 7)
// is an anchor: the user or the time service may set it, so a step or a drift against QPC is "unknown", never a
// finding. A sleep of the PC (EVT SLEEPGAP) starts a new stretch, because the clocks do not count it alike.
//
// The tick-based clocks advance in steps of the timer interrupt (about 15.6 ms). A line through such values is off
// by at most 3 x step / span in its slope (bounded errors, evenly spread samples), so every limit gets the
// resolution of both clocks on top: an honest short take never becomes a finding, it only proves less.
//
// QPC of a seal is also compared with the time of the seal. That time is the QPC up to which the ring was emptied, and it moves on with the QPC
// that the game's threads read; the eight clocks are read behind it on the recorder's own thread. So this QPC is never before it by more than
// x1_seal_ms, unless QPC runs faster on the threads of the game. It may be a long time behind it: the thread of the recorder did not run.
//
// Samples whose clock reading was pre-empted (seal flag 2) are left out. Under Wine (HEAD tag 10 wine not 0) the
// shared page is emulated: its pairs are "unknown".

#include "SrmRule.h"

namespace srmd {

namespace {

enum
{
	kClocks = 8,
	kQpc = 0, kTsc = 1, kTick64 = 2, kTickGt = 3, kSysPrecise = 4, kUnbiased = 5, kInterrupt = 6, kSysPage = 7,
	kMaxSamples = 1u << 18,		// 48 hours of seals are 172 800; 20 MiB at most (E.12, VerifyBudget)
	kMaxLines = 6
};

struct SSample
{
	uint64_t t_us;
	uint32_t stretch;
	uint64_t clock[kClocks];
};

// Seconds per unit of each clock; 0: unknown (rdtsc).
double Unit(int c, double qpc_frequency)
{
	switch (c) {
	case kQpc: return 1.0 / qpc_frequency;
	case kTick64: case kTickGt: return 0.001;
	case kSysPrecise: case kUnbiased: case kInterrupt: case kSysPage: return 1e-7;
	default: return 0;
	}
}

// How far one reading can be from the true time: the step of the clock and the time the eight reads take
// (pre-empted samples, those above 200 us, are left out).
double Resolution(int c)
{
	switch (c) {
	case kQpc: case kTsc: case kSysPrecise: return 0.0002;
	default: return 0.0162;		// one interrupt step of 15.625 ms and the read time
	}
}

const char* Name(int c)
{
	static const char* const k[kClocks] = { "QPC", "rdtsc", "tick count", "timeGetTime", "system time",
		"unbiased interrupt time", "interrupt time", "shared-page system time" };
	return k[c];
}

// A relative error in ppm for the text; above a billion it says a billion (a clock that does not run at all).
int Ppm(double e)
{
	const double ppm = e * 1e6 + 0.5;
	return ppm >= 1e9 ? 1000000000 : int(ppm);
}

struct SFit { double a, b; bool ok; };

// y = a + b x by least squares over the samples [from, to) of one stretch, x and y in units of clock cx, cy relative
// to the first sample. Doubles at 53 bits: VerifyFile sets the precision (F.8).
SFit Fit(const CVerifyArray<SSample>& s, uint32_t from, uint32_t to, int cx, int cy, const double* ux, const double* uy)
{
	SFit f = { 0, 0, false };
	const uint32_t n = to - from;
	if (n < 3)
		return f;
	double mx = 0, my = 0;
	for (uint32_t i = from; i < to; ++i) {
		mx += double(int64_t(s[i].clock[cx] - s[from].clock[cx])) * *ux;
		my += double(int64_t(s[i].clock[cy] - s[from].clock[cy])) * *uy;
	}
	mx /= n;
	my /= n;
	double sxx = 0, sxy = 0;
	for (uint32_t i = from; i < to; ++i) {
		const double x = double(int64_t(s[i].clock[cx] - s[from].clock[cx])) * *ux - mx;
		const double y = double(int64_t(s[i].clock[cy] - s[from].clock[cy])) * *uy - my;
		sxx += x * x;
		sxy += x * y;
	}
	if (!(sxx > 0))
		return f;
	f.b = sxy / sxx;
	f.a = my - f.b * mx;
	f.ok = true;
	return f;
}

class CRuleX01 : public IRule
{
public:
	CRuleX01() : m_stretch(0), m_break(false), m_preempted(0), m_full(false), m_early(0), m_early_at(0), m_early_ms(0) {}

	uint64_t Streams() const override { return uint64_t(1) << BT_EVT; }

	void Record(const STakeFacts&, const SBlockHeader&, uint64_t, uint8_t type, const uint8_t*, size_t) override
	{
		if (type == EVT_SLEEPGAP)
			m_break = true;
	}

	void Seal(const STakeFacts& f, const SSealPayload& s) override
	{
		if (m_break && m_samples.Count() && m_samples[m_samples.Count() - 1].stretch == m_stretch)
			++m_stretch;
		m_break = false;
		if (s.flags & SEF_PREEMPTED) {
			++m_preempted;
			return;
		}
		if (f.has_clock && f.clock.qpc_frequency) {
			const double ms = double(s.t_us) * 0.001 - double(int64_t(s.clock[kQpc] - f.clock.qpc)) / double(f.clock.qpc_frequency) * 1000;
			if (ms > double(f.policy->LimitMicro("x1_seal_ms", 5000000)) * 1e-6) {
				if (!m_early++)
					m_early_at = s.t_us;
				if (ms > m_early_ms)
					m_early_ms = ms;
			}
		}
		SSample x;
		x.t_us = s.t_us;
		x.stretch = m_stretch;
		memcpy(x.clock, s.clock, sizeof(x.clock));
		// timeGetTime is kept in its low 32 bits: unwrap it against the sample before.
		if (m_samples.Count()) {
			const SSample& p = m_samples[m_samples.Count() - 1];
			x.clock[kTickGt] = (p.clock[kTickGt] & ~uint64_t(0xFFFFFFFFu)) | (s.clock[kTickGt] & 0xFFFFFFFFu);
			if (x.clock[kTickGt] < p.clock[kTickGt])
				x.clock[kTickGt] += uint64_t(1) << 32;
		} else {
			x.clock[kTickGt] = s.clock[kTickGt] & 0xFFFFFFFFu;
		}
		if (!m_samples.Push(x, kMaxSamples))
			m_full = true;
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		if (!f.has_clock || f.clock.qpc_frequency == 0) {
			out.Add("X1", VR_UNKNOWN, 0, "no QPC frequency in the file");
			return true;
		}
		if (m_early) {
			char at[32];
			FormatDemoTime(m_early_at, true, at, sizeof(at));
			out.Add("X1", VR_FINDING, m_early_at, "QPC of %u seals is before the time of the seal, by %d ms at most, first at %s: QPC ran faster for the game", m_early,
				m_early_ms < 1e9 ? int(m_early_ms + 0.5) : 1000000000, at);
		}
		if (m_samples.Count() < 3 && m_full) {
			out.Add("X1", VR_UNKNOWN, 0, "too many records; there was no room for the clock samples");
			return true;
		}
		if (m_samples.Count() < 3) {
			out.Add("X1", VR_UNKNOWN, 0, "%u clock samples, too few for a line", m_samples.Count());
			return true;
		}
		m_slope = double(f.policy->LimitMicro("x1_slope_ppm", 500000000)) * 1e-12;	// ppm in millionths
		m_residual = double(f.policy->LimitMicro("x1_residual_ms", 50000000)) * 1e-9;
		const int64_t window = f.policy->LimitMicro("x1_window_s", 60000000);
		m_window_us = window > 0 ? uint64_t(window) : 60000000;
		const bool wine = Wine(f);

		// A clock that never moves is not there (system time before Windows 8 is 0).
		bool present[kClocks];
		for (int c = 0; c < kClocks; ++c) {
			present[c] = false;
			for (uint32_t i = 1; i < m_samples.Count() && !present[c]; ++i)
				present[c] = m_samples[i].clock[c] != m_samples[0].clock[c];
		}

		static const int kPairs[] = { kQpc, kTsc, kTick64, kTickGt, kUnbiased, kInterrupt };
		const size_t np = sizeof(kPairs) / sizeof(kPairs[0]);
		uint32_t pairs = 0, findings = 0;
		double worst = 0;
		for (size_t i = 0; i < np; ++i) {
			for (size_t j = i + 1; j < np; ++j) {
				const int cx = kPairs[i], cy = kPairs[j];
				if (!present[cx] || !present[cy])
					continue;
				if (wine && (cx == kInterrupt || cy == kInterrupt))
					continue;
				++pairs;
				Pair(f, cx, cy, out, findings, worst);
			}
		}
		if (findings > kMaxLines)
			out.Add("X1", VR_FINDING, 0, "%u more clock pairs disagree", findings - kMaxLines);
		if (wine)
			out.Add("X1", VR_UNKNOWN, 0, "shared-page clocks under Wine");
		Anchor(f, present, wine, out);
		if (m_full)
			out.Add("X1", VR_UNKNOWN, 0, "more than %u clock samples; the rest was not used", m_samples.Count());
		if (!pairs) {
			out.Add("X1", VR_UNKNOWN, 0, "fewer than two clocks moved");
		} else if (!findings && !m_early) {
			out.Add("X1", VR_PASS, 0, "%u clock samples in %u stretches (%u pre-empted left out); %u clock pairs agree, "
				"largest slope error %d ppm", m_samples.Count(), m_samples[m_samples.Count() - 1].stretch + 1, m_preempted, pairs,
				Ppm(worst));
		}
		return true;
	}

private:
	static bool Wine(const STakeFacts& f)
	{
		uint8_t* head = static_cast<uint8_t*>(malloc(kMaxHead));
		size_t n = 0;
		CHeadReader r;
		char value[64];
		const bool found = head && RuleReadHead(f, head, kMaxHead, n) && r.Open(head, n)
			&& r.Value(HT_MACHINE, "wine", value, sizeof(value));
		free(head);
		return found && value[0] && strcmp(value, "0") != 0;
	}

	// Units of x and y; rdtsc (unit 0) takes the rate the stretch gives it against the other clock.
	void Pair(const STakeFacts& f, int cx, int cy, CRuleOut& out, uint32_t& findings, double& worst)
	{
		const double fq = double(f.clock.qpc_frequency);
		const double rx = Resolution(cx), ry = Resolution(cy);
		bool reported = false;
		uint32_t from = 0;
		while (from < m_samples.Count() && !reported) {
			uint32_t to = from;
			while (to < m_samples.Count() && m_samples[to].stretch == m_samples[from].stretch)
				++to;
			double ux = Unit(cx, fq), uy = Unit(cy, fq);
			bool free_rate = false;
			if (ux == 0 || uy == 0) {
				// rdtsc against a clock of known unit: its rate is what the stretch says.
				free_rate = true;
				const double one = 1.0;
				const SFit raw = ux == 0 ? Fit(m_samples, from, to, cy, cx, &uy, &one) : Fit(m_samples, from, to, cx, cy, &ux, &one);
				if (!raw.ok || !(raw.b > 0)) {
					from = to;
					continue;
				}
				if (ux == 0)
					ux = 1.0 / raw.b;
				else
					uy = 1.0 / raw.b;
			}
			const SFit line = Fit(m_samples, from, to, cx, cy, &ux, &uy);
			if (!line.ok) {
				from = to;
				continue;
			}
			const double span = Span(from, to, cx, ux);
			const double tol = m_slope + 3.0 * (rx + ry) / span;
			if (!free_rate) {
				const double err = line.b > 1 ? line.b - 1 : 1 - line.b;
				if (err > tol) {
					char text[160], len[32];
					FormatSeconds(uint64_t(span * 1e6), len, sizeof(len));
					snprintf(text, sizeof(text), "%s against %s: slope off by %d ppm over %s s", Name(cy), Name(cx),
						Ppm(err), len);
					Find(out, findings, m_samples[from].t_us, text);
					reported = true;
					break;
				}
				if (err > worst)
					worst = err;
			}
			// Windows of the stretch.
			uint32_t w = from;
			while (w < to && !reported) {
				uint32_t we = w;
				while (we < to && m_samples[we].t_us - m_samples[w].t_us < m_window_us)
					++we;
				const SFit wl = Fit(m_samples, w, we, cx, cy, &ux, &uy);
				const double wspan = Span(w, we, cx, ux);
				if (wl.ok && wspan > 0) {
					const double wtol = m_slope + 3.0 * (rx + ry) / wspan;
					const double d = wl.b > line.b ? wl.b - line.b : line.b - wl.b;
					if (d > wtol) {
						char text[160], len[32];
						FormatSeconds(uint64_t(wspan * 1e6), len, sizeof(len));
						snprintf(text, sizeof(text), "%s against %s: slope changes by %d ppm in %s s", Name(cy), Name(cx),
							Ppm(d), len);
						Find(out, findings, m_samples[w].t_us, text);
						reported = true;
					}
				}
				w = we;
			}
			// Residuals.
			for (uint32_t i = from; i < to && !reported; ++i) {
				const double x = double(int64_t(m_samples[i].clock[cx] - m_samples[from].clock[cx])) * ux;
				const double y = double(int64_t(m_samples[i].clock[cy] - m_samples[from].clock[cy])) * uy;
				const double r = y - (line.a + line.b * x);
				const double ar = r < 0 ? -r : r;
				if (ar > m_residual + rx + ry) {
					char text[160];
					snprintf(text, sizeof(text), "%s against %s: off its line by %d ms", Name(cy), Name(cx),
						ar < 1e6 ? int(ar * 1000 + 0.5) : 1000000000);
					Find(out, findings, m_samples[i].t_us, text);
					reported = true;
				}
			}
			from = to;
		}
	}

	double Span(uint32_t from, uint32_t to, int c, double unit) const
	{
		if (to <= from + 1)
			return 0;
		return double(int64_t(m_samples[to - 1].clock[c] - m_samples[from].clock[c])) * unit;
	}

	void Find(CRuleOut& out, uint32_t& findings, uint64_t t, const char* text)
	{
		char at[32];
		FormatDemoTime(t, true, at, sizeof(at));
		if (++findings <= kMaxLines)
			out.Add("X1", VR_FINDING, t, "%s, at %s", text, at);
	}

	// System time against QPC: a step or a drift is the user's or the time service's business (unknown).
	void Anchor(const STakeFacts& f, const bool* present, bool wine, CRuleOut& out)
	{
		const double fq = double(f.clock.qpc_frequency);
		static const int kAnchors[] = { kSysPrecise, kSysPage };
		for (size_t k = 0; k < 2; ++k) {
			const int c = kAnchors[k];
			if (!present[c] || !present[kQpc] || (wine && c == kSysPage))
				continue;
			const double ux = Unit(kQpc, fq), uy = Unit(c, fq);
			uint32_t from = 0;
			bool off = false;
			uint64_t at = 0;
			while (from < m_samples.Count() && !off) {
				uint32_t to = from;
				while (to < m_samples.Count() && m_samples[to].stretch == m_samples[from].stretch)
					++to;
				const SFit line = Fit(m_samples, from, to, kQpc, c, &ux, &uy);
				const double span = Span(from, to, kQpc, ux);
				if (line.ok && span > 0) {
					const double err = line.b > 1 ? line.b - 1 : 1 - line.b;
					if (err > m_slope + 3.0 * (Resolution(kQpc) + Resolution(c)) / span) {
						off = true;
						at = m_samples[from].t_us;
					}
					for (uint32_t i = from; i < to && !off; ++i) {
						const double x = double(int64_t(m_samples[i].clock[kQpc] - m_samples[from].clock[kQpc])) * ux;
						const double y = double(int64_t(m_samples[i].clock[c] - m_samples[from].clock[c])) * uy;
						const double r = y - (line.a + line.b * x);
						if ((r < 0 ? -r : r) > m_residual + Resolution(kQpc) + Resolution(c)) {
							off = true;
							at = m_samples[i].t_us;
						}
					}
				}
				from = to;
			}
			if (off) {
				char text[32];
				FormatDemoTime(at, true, text, sizeof(text));
				out.Add("X1", VR_UNKNOWN, at, "%s steps or drifts against QPC at %s (an anchor only)", Name(c), text);
			}
		}
	}

	CVerifyArray<SSample> m_samples;
	uint32_t m_stretch;
	bool m_break;
	uint32_t m_preempted;
	bool m_full;
	uint32_t m_early;				// seals whose QPC is before their time
	uint64_t m_early_at;
	double m_early_ms;
	double m_slope, m_residual;
	uint64_t m_window_us;
};

}	// namespace

IRule* MakeRuleX01() { return new (std::nothrow) CRuleX01; }

}	// namespace srmd
