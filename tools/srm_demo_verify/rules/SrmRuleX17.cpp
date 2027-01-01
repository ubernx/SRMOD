// X17 (F.6, R7): TAS-like facts need the TAS mark. The TAS code pushes a sticky feature bit when it acts (D.2 row
// 35); this rule is the back-up for a push that is missing. Two facts no honest game without TAS tools produces:
//
// - a frame with the flag "timers driven" or "lockstep branch" (FRAME F flags 6 and 9): only the TAS clock drives
//   the engine's timers;
// - delivered input without a device record: CInput dispatches a press, a release, a mouse move or a wheel turn only
//   for an item that GetDeviceData returned in the same update, and hook 11 records those items before anything can
//   be added (Xr_input.cpp:331, 406). An added item has no device record behind it.
//
// Hold events (kinds 2 and 5) come from the held state, not from an item, and need none. A masked key (255, F.9)
// matches any key. An item is matched within x17_match_ms of its device record. Input of a group that lost records
// (GAP) is not judged. While the bit of any tool is set the facts are explained: no finding. A plug-in of the demo editor is no
// such tool (RuleTools).

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kPool = 512, kDimofsX = 0, kDimofsY = 4, kDimofsZ = 8, kDimofsButton0 = 12 };

struct SItem { uint64_t t_us; uint8_t device, offset; bool press; };

class CRuleX17 : public IRule
{
public:
	CRuleX17()
		: m_ready(false), m_seq(~0u), m_have_base(false), m_frames(0), m_driven(0), m_driven_at(0), m_inputs(0),
		m_unmatched(0), m_unmatched_at(0), m_group_unmatched(0), m_group_at(0), m_group_gap(false), m_excused(0),
		m_pool_first(0), m_pool_at(0), m_pool_us(0), m_match_us(100000)
	{
		memset(m_pool, 0, sizeof(m_pool));
		memset(m_free, 0, sizeof(m_free));
		memset(m_free_keys, 0, sizeof(m_free_keys));
	}

	uint64_t Streams() const override
	{
		return (uint64_t(1) << BT_FRAME) | (uint64_t(1) << BT_INPUT) | (uint64_t(1) << BT_EVT);
	}

	void Record(const STakeFacts& f, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (!m_ready) {
			m_ready = true;
			const int64_t ms = f.policy->LimitMicro("x17_match_ms", 100000000);
			m_match_us = ms > 0 ? uint64_t(ms / 1000) : 0;
		}
		if (h.flags & BF_GAP)
			m_group_gap = true;
		if (h.type == BT_EVT) {
			if (type == EVT_GAP)
				m_group_gap = true;
			return;
		}
		if (h.type == BT_FRAME) {
			SFrameRec r;
			if (type == FRAME_F && h.seq == m_frame_seq && m_frame_base_ok && Decode(body, n, m_frame_base, r)) {
				++m_frames;
				if (r.flags & (FRF_TIMERS_DRIVEN | FRF_DRIVEN_BRANCH)) {
					if (!m_driven++)
						m_driven_at = t;
				}
				Advance(m_frame_base, r);
			} else if (type == FRAME_ANCHOR) {
				m_frame_seq = h.seq;
				m_frame_base_ok = Decode(body, n, m_frame_base);
			} else if (type == FRAME_F) {
				m_frame_base_ok = false;
			}
			return;
		}
		// INPUT
		if (h.seq != m_seq) {
			m_seq = h.seq;
			memset(&m_base, 0, sizeof(m_base));
			m_have_base = true;
		}
		if (type == INPUT_DEVICE) {
			SInputDeviceView v;
			if (!m_have_base || !Decode(body, n, m_base, v)) {
				m_have_base = false;
				return;
			}
			SInputItem it;
			Expire(t);
			for (uint32_t i = 0; i < v.count && Item(v, i, it); ++i) {
				if (m_pool_at - m_pool_first == kPool)
					Drop();
				const SItem p = { t, v.device, uint8_t(it.offset < kOther || it.offset == kMaskedKey ? it.offset : kOther), (it.data & 0x80) != 0 };
				Mark(m_pool_at % kPool, p, true);
				m_pool[m_pool_at++ % kPool] = p;
			}
			Advance(m_base, v);
		} else if (type == INPUT_DELIVERED) {
			SInputDelivered d;
			if (Decode(body, n, d))
				Delivered(t, d);
		}
	}

	void Seal(const STakeFacts&, const SSealPayload&) override
	{
		if (m_group_unmatched) {
			if (m_group_gap) {
				m_excused += m_group_unmatched;
			} else {
				if (!m_unmatched)
					m_unmatched_at = m_group_at;
				m_unmatched += m_group_unmatched;
			}
		}
		m_group_unmatched = 0;
		m_group_gap = false;
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		Seal(f, SSealPayload());	// input after the last seal is never delivered; this only clears the counters
		if (!m_frames && !m_inputs) {
			out.Add("X17", VR_UNKNOWN, 0, "no frame or input records");
			return true;
		}
		char a[32], b[32], text[160];
		text[0] = 0;
		if (m_driven) {
			FormatDemoTime(m_driven_at, true, a, sizeof(a));
			snprintf(text, sizeof(text), "%u frames with driven timers (first at %s)", m_driven, a);
		}
		if (m_unmatched) {
			FormatDemoTime(m_unmatched_at, true, b, sizeof(b));
			const size_t used = strlen(text);
			snprintf(text + used, sizeof(text) - used, "%s%u input events without a device record (first at %s)",
				used ? ", " : "", m_unmatched, b);
		}
		if (text[0] && !RuleTools(f)) {
			out.Add("X17", VR_FINDING, m_driven ? m_driven_at : m_unmatched_at, "TAS-like facts without the TAS mark: %s", text);
			return true;
		}
		if (text[0])
			out.Add("X17", VR_PASS, 0, "TAS-like facts carry the TAS mark: %s", text);
		else
			out.Add("X17", VR_PASS, 0, "%u frames without driven timers; %u delivered input events, each with a device record",
				m_frames, m_inputs);
		if (m_excused)
			out.Add("X17", VR_UNKNOWN, 0, "%u input events in groups that lost records", m_excused);
		return true;
	}

private:
	// The pool holds the last items in the order of their times. For every kind of item it has one bit per place, set while no
	// event has taken the item, so that an event finds the first one that fits without a walk over the pool.
	enum { kOther = 254, kWords = kPool / 32 };	// kOther: an offset that no key and no button has. 255 is a masked key

	static void Bit(uint32_t* bits, uint32_t place, bool on)
	{
		if (on)
			bits[place / 32] |= 1u << place % 32;
		else
			bits[place / 32] &= ~(1u << place % 32);
	}
	void Mark(uint32_t place, const SItem& p, bool on)
	{
		Bit(m_free[p.device][p.press][p.offset], place, on);
		if (!p.device)
			Bit(m_free_keys[p.press], place, on);
	}
	void Drop()
	{
		const uint32_t place = m_pool_first++ % kPool;
		Mark(place, m_pool[place], false);
	}
	// Items from before the match time go. Times of this stream only go back in a file that no recorder wrote; then all go.
	void Expire(uint64_t t)
	{
		while (m_pool_first != m_pool_at && (t < m_pool_us || t - m_pool[m_pool_first % kPool].t_us > m_match_us))
			Drop();
		m_pool_us = t;
	}

	// Takes the first free item among those of the two lists; false: none.
	bool Take(const uint32_t* a, const uint32_t* b)
	{
		const uint32_t first = m_pool_first % kPool;
		for (uint32_t i = 0; i <= kWords; ++i) {
			const uint32_t word = (first / 32 + i) % kWords;
			uint32_t bits = a[word] | b[word];
			if (!i)
				bits &= ~0u << first % 32;
			else if (i == kWords)
				bits &= ~(~0u << first % 32);
			if (!bits)
				continue;
			uint32_t place = word * 32;
			for (; !(bits & 1); bits >>= 1)
				++place;
			Mark(place, m_pool[place], false);
			return true;
		}
		return false;
	}
	// All free items of the mouse at this offset.
	bool TakeAll(uint32_t offset)
	{
		bool found = false;
		for (auto& press : m_free[1])
			for (uint32_t& bits : press[offset]) {
				found = found || bits;
				bits = 0;
			}
		return found;
	}
	bool Key(uint32_t key, bool press)
	{
		if (key == kMaskedKey)
			return Take(m_free_keys[press], m_free_keys[press]);
		const uint32_t* const masked = m_free[0][press][kMaskedKey];
		return Take(key < kOther ? m_free[0][press][key] : masked, masked);
	}
	// The recorder names a button by its number; its offset counts from kDimofsButton0.
	bool Button(uint32_t key, bool press)
	{
		if (key >= kOther - kDimofsButton0)
			return false;
		const uint32_t* const number = m_free[1][press][kDimofsButton0 + key];
		return Take(number, key >= kDimofsButton0 ? m_free[1][press][key] : number);
	}

	void Delivered(uint64_t t, const SInputDelivered& d)
	{
		bool ok = true;
		Expire(t);
		switch (d.kind) {
		case 0: case 1: ok = Key(d.key, d.kind == 0); break;
		case 3: case 4: ok = Button(d.key, d.kind == 3); break;
		case 6:
			ok = TakeAll(kDimofsX);
			ok = TakeAll(kDimofsY) || ok;
			break;
		case 7: ok = TakeAll(kDimofsZ); break;
		default: return;		// holds
		}
		++m_inputs;
		if (!ok && !m_group_unmatched++)
			m_group_at = t;
	}

	bool m_ready;
	uint32_t m_seq;
	bool m_have_base;
	SInputBase m_base;
	uint32_t m_frame_seq = ~0u;
	bool m_frame_base_ok = false;
	SFrameAnchor m_frame_base = {};
	uint32_t m_frames, m_driven;
	uint64_t m_driven_at;
	uint32_t m_inputs, m_unmatched;
	uint64_t m_unmatched_at;
	uint32_t m_group_unmatched;
	uint64_t m_group_at;
	bool m_group_gap;
	uint32_t m_excused;
	SItem m_pool[kPool];
	uint32_t m_pool_first, m_pool_at;		// the oldest item and the place of the next one, counted without end
	uint64_t m_pool_us;						// the time of the last record of the stream
	uint32_t m_free[2][2][256][kWords];		// [device][press][offset]
	uint32_t m_free_keys[2][kWords];		// of all keys
	uint64_t m_match_us;
};

}	// namespace

IRule* MakeRuleX17() { return new (std::nothrow) CRuleX17; }

}	// namespace srmd
