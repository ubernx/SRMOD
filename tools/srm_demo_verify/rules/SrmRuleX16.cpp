// X16 (F.6): the time between two seals. The writer seals once a second in every phase, so a longer pause means its
// thread did not run: a busy PC, a stopped process, or a thread held while a file is swapped (F.3). These look the same, so
// a gap is only listed, with what the frames did meanwhile. A finding is a gap that no busy PC explains by its length. A
// loading phase may starve the writer, and a dropped ring (GAP) or a sleeping PC (SLEEPGAP) has its own record; those
// pauses are no gaps here.
//
// The time of a seal is its t_us, the moment up to which the writer had emptied the ring. The take starts at 0, so
// the first seal is measured from there.
//
// Hashed late: a HASH with the status "re-read" (or "re-read, was held") for a file of a hashed class that was opened in the gap or shortly before
// it. What a pause buys is time to put a file back before it is hashed, so these files are listed beside the gap. No
// finding: the recorder reads every big file and every save again for its hash (F.3), and a writer that did not run
// hashes whatever the game opened meanwhile only behind the gap. "Changed since open" and "unreadable" are findings of
// X10, with a gap or without one.
// Not for an OPEN "written by the game": that is the game's own save, not a
// file it read. Not for a file of the start scan: the recorder reads all of these itself (F.3), so every
// honest take whose first seconds were slow would list hundreds of them. Not for a HASH that a seal from before the gap
// covers either: the gap bought nothing there. An OPEN and its HASH may be written long after their times, so they are
// compared at the end.

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kMaxFiles = 1u << 20, kMaxGaps = 1u << 16, kName = 84 };

class CRuleX16 : public IRule
{
public:
	CRuleX16() : m_dict(1u << DK_FILE), m_last_us(0), m_last_loading(false), m_excused(false), m_full(false), m_seals(0),
		m_count(0), m_long(0), m_longest_ok(0), m_longest(), m_frame_us(0), m_frames(0), m_step(0) {}

	uint64_t Streams() const override
	{
		return (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_DICT) | (uint64_t(1) << BT_LEDGER) | (uint64_t(1) << BT_FRAME);
	}

	void Record(const STakeFacts&, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (h.flags & BF_GAP)
			m_excused = true;
		if (h.type == BT_EVT) {
			if (type == EVT_GAP || type == EVT_SLEEPGAP)
				m_excused = true;
		} else if (h.type == BT_DICT) {
			m_dict.Record(type, body, n);
		} else if (h.type == BT_FRAME) {
			if (type == FRAME_F)
				Frame(t);
		} else if (type == LEDGER_OPEN) {
			SLedgerOpen o;
			if (Decode(body, n, o) && RuleHashed(o.cls) && !(o.flags & (OPF_WRITTEN | OPF_START_SCAN))) {
				const SOpen x = { t, o.ref, o.file };
				m_full = !m_opens.Push(x, kMaxFiles) || m_full;
			}
		} else if (type == LEDGER_HASH) {
			SLedgerHash hh;
			if (Decode(body, n, hh) && (hh.status == HASH_REREAD || hh.status == HASH_HELD)) {
				const SLate x = { hh.ref, m_seals };
				m_full = !m_late.Push(x, kMaxFiles) || m_full;
			}
		}
	}

	void Seal(const STakeFacts& facts, const SSealPayload& s) override
	{
		const int64_t limit = facts.policy->LimitMicro("x16_seal_gap_s", 3000000);
		const int64_t limit_long = facts.policy->LimitMicro("x16_seal_gap_long_s", 30000000);
		const uint64_t gap = s.t_us > m_last_us ? s.t_us - m_last_us : 0;
		const bool loading = (s.flags & SEF_LOADING) != 0;
		const bool above = limit >= 0 && gap > uint64_t(limit), too_long = limit_long >= 0 && gap > uint64_t(limit_long);
		if ((above || too_long) && !loading && !m_last_loading && !m_excused) {
			// The last frame may reach over the seal.
			Step(s.t_us);
			const SGap x = { m_last_us, s.t_us, m_step, m_frames, m_seals };
			++m_count;
			m_long += too_long;
			if (gap > m_longest.to - m_longest.from)
				m_longest = x;
			m_full = !m_gaps.Push(x, kMaxGaps) || m_full;
		} else if (gap > m_longest_ok) {
			m_longest_ok = gap;
		}
		++m_seals;
		m_last_us = s.t_us;
		m_last_loading = loading;
		m_excused = false;
		m_frames = 0;
		m_step = 0;
	}

	bool Finish(const STakeFacts& facts, CRuleOut& out) override
	{
		if (!m_seals) {
			out.Add("X16", VR_UNKNOWN, 0, "no seal in the file");
			return true;
		}
		char a[32], b[32], c[32], frames[64];
		if (!m_count) {
			FormatSeconds(m_longest_ok, a, sizeof(a));
			out.Add("X16", VR_PASS, 0, "%u seals, at most %s s apart outside loads and gaps", m_seals, a);
			return true;
		}
		const uint64_t gap = m_longest.to - m_longest.from;
		FormatSeconds(gap, a, sizeof(a));
		FormatDemoTime(m_longest.from, true, b, sizeof(b));
		if (m_long == 1) {
			out.Add("X16", VR_FINDING, m_longest.from, "seal gap of %s s at %s", a, b);
		} else if (m_long) {
			FormatSeconds(uint64_t(facts.policy->LimitMicro("x16_seal_gap_long_s", 30000000)), c, sizeof(c));
			out.Add("X16", VR_FINDING, m_longest.from, "%u seal gaps above %s s, the longest %s s at %s", m_long, c, a, b);
		}
		if (m_longest.step >= gap / 2) {
			FormatSeconds(m_longest.step, c, sizeof(c));
			snprintf(frames, sizeof(frames), "one frame took %s s of it", c);
		} else {
			snprintf(frames, sizeof(frames), "the game went on, %u frames in it", m_longest.frames);
		}
		if (m_count == 1) {
			out.Add("X16", VR_LISTED, m_longest.from, "seal gap of %s s at %s; %s", a, b, frames);
		} else {
			const int64_t limit = facts.policy->LimitMicro("x16_seal_gap_s", 3000000);
			FormatSeconds(limit > 0 ? uint64_t(limit) : 0, c, sizeof(c));
			out.Add("X16", VR_LISTED, m_longest.from, "%u seal gaps above %s s, the longest %s s at %s; %s", m_count, c, a, b, frames);
		}
		Late(facts, out);
		if (m_full)
			out.Add("X16", VR_UNKNOWN, 0, "too many ledger records or gaps; some were not looked at");
		return true;
	}

private:
	struct SOpen { uint64_t t_us; uint32_t ref, file; };
	struct SLate { uint32_t ref, seals; };						// seals: how many stood before the HASH
	struct SGap { uint64_t from, to, step; uint32_t frames, seals; };	// step: the part of the gap that the longest frame took

	void Frame(uint64_t t)
	{
		Step(t);
		if (t > m_last_us)
			++m_frames;
		if (t > m_frame_us)
			m_frame_us = t;
	}
	// From the frame before to 't', as far as it lies behind the last seal.
	void Step(uint64_t t)
	{
		const uint64_t from = m_frame_us > m_last_us ? m_frame_us : m_last_us;
		if (t > from && t - from > m_step)
			m_step = t - from;
	}

	// The files that were hashed late across a gap.
	void Late(const STakeFacts& facts, CRuleOut& out)
	{
		const int64_t w = facts.policy->LimitMicro("x16_reread_window_s", 3000000);
		const uint64_t window = w > 0 ? uint64_t(w) : 0;
		if (m_late.Count() > 1)
			HeapSort(&m_late[0], m_late.Count(), [](const SLate& a, const SLate& b) { return a.ref != b.ref ? a.ref < b.ref : a.seals < b.seals; });
		uint32_t files = 0;
		SOpen first = {};
		SGap at = {};
		for (uint32_t i = 0; i < m_opens.Count(); ++i) {
			const SOpen& o = m_opens[i];
			// The first gap that ends at or after the OPEN; the gaps rise and do not overlap.
			uint32_t lo = 0, hi = m_gaps.Count();
			while (lo < hi) {
				const uint32_t mid = lo + (hi - lo) / 2;
				if (m_gaps[mid].to < o.t_us)
					lo = mid + 1;
				else
					hi = mid;
			}
			if (lo == m_gaps.Count() || o.t_us + window < m_gaps[lo].from || !IsLate(o, m_gaps[lo].seals))
				continue;
			if (!files || o.t_us < first.t_us) {
				first = o;
				at = m_gaps[lo];
			}
			++files;
		}
		if (!files)
			return;
		char name[kName], a[32], b[32];
		uint32_t n = 0;
		const char* s = m_dict.Find(first.file, DK_FILE, n);
		if (!s) {
			s = "?";
			n = 1;
		}
		// A long name keeps its end.
		if (n < sizeof(name))
			snprintf(name, sizeof(name), "%.*s", int(n), s);
		else
			snprintf(name, sizeof(name), "...%.*s", int(sizeof(name) - 4), s + n - (sizeof(name) - 4));
		FormatSeconds(at.to - at.from, a, sizeof(a));
		FormatDemoTime(at.from, true, b, sizeof(b));
		if (files == 1)
			out.Add("X16", VR_LISTED, first.t_us, "file %s hashed late across the seal gap of %s s at %s", name, a, b);
		else
			out.Add("X16", VR_LISTED, first.t_us, "%u files hashed late across seal gaps, the first %s, gap of %s s at %s", files, name, a, b);
	}
	// Hashed late, and behind the first 'seals' seals.
	bool IsLate(const SOpen& o, uint32_t seals) const
	{
		uint32_t lo = 0, hi = m_late.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (m_late[mid].ref < o.ref)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo < m_late.Count() && m_late[lo].ref == o.ref && m_late[lo].seals >= seals;
	}

	CRuleDict m_dict;
	CVerifyArray<SOpen> m_opens;	// files of a hashed class that the game read
	CVerifyArray<SLate> m_late;		// the files that the recorder read again for their hash
	CVerifyArray<SGap> m_gaps;
	uint64_t m_last_us;
	bool m_last_loading, m_excused, m_full;
	uint32_t m_seals, m_count, m_long;
	uint64_t m_longest_ok;
	SGap m_longest;
	uint64_t m_frame_us;			// the last frame
	uint32_t m_frames;				// since the last seal
	uint64_t m_step;				// the longest of them
};

}	// namespace

IRule* MakeRuleX16() { return new (std::nothrow) CRuleX16; }

}	// namespace srmd
