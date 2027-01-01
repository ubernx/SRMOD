// X4 (F.6): every key event has the one before it in the chain: received by the level (hook 13, LEVEL) after CInput
// delivered it (hook 12, DELIVERED) after the device gave it (hook 11, DEVICE), all in one thread within one frame.
//
//   received:  a press, hold, mouse move or wheel turn needs the delivered event of the same key or button. The level
//              presses held keys again by itself when it becomes the input receiver (CLevel::IR_OnActivate: a menu or the
//              console closed), so a press without a delivered one is accepted within a second of such a change (MENU,
//              FOCUS, PAUSE, KERNEL, SEQUENCE, or a masked key, which says that another receiver was on top) and for a
//              key that the device records show held. The releases that the engine makes when a receiver goes
//              (IInputReceiver::IR_OnDeactivate) have none either: a release is not judged. A tutorial of the game stands in
//              front of the level and passes its keys on (CUISequencer): the recorder masks them where they are delivered, so
//              a hold is accepted also behind a masked one of the same frame.
//   delivered: a press, release, button, move or wheel needs its device item, as in X17. A hold comes from the state of
//              the key: it is wrong when the device records show the key up.
//
// Findings: input without the event before it. Not judged: a second around a FOCUS record, groups that lost records,
// and a take that carries the TAS mark (the tools inject input, X17 says more).
//
// Listed: a movement bit of the wishful state goes on without a received key of its action. The binds are not in the
// file (the command "bind" has no Status), but LEVEL carries the action that the engine's bind table gave. A script or
// an effect may do that.

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kMaxEvents = 1u << 17, kKeys = 256, kButtons = 8 };
const uint64_t kSecondUs = 1000000;

// EGameActions (xr_level_controller.h) of the keys that set a bit of EMoveCommand (actor_defs.h), ActorInput.cpp.
struct SActionBit { uint32_t action, bit; };
const SActionBit kActions[] = {
	{ 9, 1u << 0 }, { 10, 1u << 1 }, { 11, 1u << 2 }, { 12, 1u << 3 },	// kFWD, kBACK, kL_STRAFE, kR_STRAFE
	{ 5, 1u << 4 }, { 6, 1u << 4 },										// kCROUCH, kCROUCH_TOGGLE
	{ 7, 1u << 5 }, { 4, 1u << 7 }, { 8, 1u << 12 },					// kACCEL, kJUMP, kSPRINT_TOGGLE
	{ 13, 1u << 13 }, { 14, 1u << 14 },									// kL_LOOKOUT, kR_LOOKOUT
};
enum { kBits = 15 };
const uint32_t kMoveBits = 0x70BF;

enum EKeyState : uint8_t { KEY_UNKNOWN, KEY_DOWN, KEY_UP };

// Device items that no delivered event took yet, per key and direction, with the time of the newest.
struct SWaiting { uint32_t n; uint64_t t_us; };
struct SAction { uint64_t t_us; uint32_t bit; };

class CRuleX04 : public IRule
{
public:
	CRuleX04()
		: m_ready(false), m_match_us(0), m_seq_input(~0u), m_have_base(false), m_seq_actor(~0u), m_have_actor(false),
		m_epoch(~0u), m_prev_known(false), m_prev_t(0), m_prev_wish(0), m_change_at(0), m_change_t(0), m_changed(false),
		m_focus_t(0), m_focused(false), m_gap(false), m_received(0), m_keys(0), m_delivered(0), m_group_received(0), m_group_delivered(0),
		m_group_t(0), m_bad_received(0), m_bad_delivered(0), m_bad_at(0), m_excused(0), m_action_at(0), m_other(0),
		m_other_at(0), m_actors(0), m_full(false)
	{
		memset(&m_base, 0, sizeof(m_base));
		memset(&m_actor, 0, sizeof(m_actor));
		memset(m_state, KEY_UNKNOWN, sizeof(m_state));
		memset(m_button, KEY_UNKNOWN, sizeof(m_button));
		memset(m_item, 0, sizeof(m_item));
		memset(m_item_keys, 0, sizeof(m_item_keys));
		memset(m_button_item, 0, sizeof(m_button_item));
		memset(m_move_item, 0, sizeof(m_move_item));
		memset(m_out_key, 0, sizeof(m_out_key));
		memset(m_out_button, 0, sizeof(m_out_button));
		memset(m_out_move, 0, sizeof(m_out_move));
		m_hold_masked = 0;
		memset(m_hold_key, 0, sizeof(m_hold_key));
		memset(m_hold_button, 0, sizeof(m_hold_button));
		memset(m_action_t, 0, sizeof(m_action_t));
		memset(m_action_known, 0, sizeof(m_action_known));
	}

	uint64_t Streams() const override
	{
		return (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_INPUT) | (uint64_t(1) << BT_ACTOR);
	}

	void Record(const STakeFacts& f, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (!m_ready) {
			m_ready = true;
			const int64_t ms = f.policy->LimitMicro("x4_match_ms", 100000000);
			m_match_us = ms > 0 ? uint64_t(ms / 1000) : 0;
		}
		if (h.flags & BF_GAP)
			m_gap = true;
		if (h.epoch != m_epoch) {
			m_epoch = h.epoch;
			m_prev_known = false;
		}
		if (h.type == BT_EVT) {
			if (type == EVT_GAP)
				m_gap = true;
			if (type == EVT_MENU || type == EVT_FOCUS || type == EVT_PAUSE || type == EVT_KERNEL || type == EVT_SEQUENCE) {
				const SChange c = { t, type == EVT_FOCUS };
				if (!m_changes.Push(c, kMaxEvents))
					m_full = m_change_lost = true;
				Accept(t);
			}
		} else if (h.type == BT_INPUT) {
			Changes(t);
			Input(h, t, type, body, n);
		} else if (type == ACTOR_A) {
			if (h.seq != m_seq_actor) {
				m_seq_actor = h.seq;
				memset(&m_actor, 0, sizeof(m_actor));
				m_have_actor = true;
			}
			SActorRec a;
			if (!m_have_actor || !Decode(body, n, m_actor, a)) {
				m_have_actor = false;
				return;
			}
			m_actor = a;
			Actor(t, a);
		}
	}

	void Seal(const STakeFacts&, const SSealPayload& s) override
	{
		Actions(~0ull);
		m_actions.Truncate(0);
		m_action_at = 0;
		if (m_action_lost)
			m_prev_known = false;
		m_action_lost = false;
		Close(m_gap, s.t_us);
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		Close(false, ~0ull);
		char a[32];
		if (m_other) {
			FormatDemoTime(m_other_at, true, a, sizeof(a));
			out.Add("X4", VR_LISTED, m_other_at, "movement state goes on without a key in %u samples, first at %s", m_other, a);
		}
		if (m_full)
			out.Add("X4", VR_UNKNOWN, 0, "too many input records; some were not looked at");
		if (!m_received && !m_delivered) {
			out.Add("X4", VR_UNKNOWN, 0, "no input events");
			return true;
		}
		if (m_bad_received || m_bad_delivered) {
			FormatDemoTime(m_bad_at, true, a, sizeof(a));
			const bool marked = RuleTools(f) != 0;
			out.Add("X4", marked ? VR_PASS : VR_FINDING, m_bad_at,
				"%u received input events that were not delivered, %u delivered ones without a device record%s, first at %s",
				m_bad_received, m_bad_delivered, marked ? ", in a take with the TAS mark" : "", a);
		} else {
			out.Add("X4", VR_PASS, 0, "%u received and %u delivered input events, each with the one before it", m_received, m_delivered);
		}
		if (!m_received)
			out.Add("X4", VR_UNKNOWN, 0, "no input records of the level");
		else if (!m_keys && m_actors)
			out.Add("X4", VR_UNKNOWN, 0, "no keys received by the level; the movement state was not checked");
		if (m_excused)
			out.Add("X4", VR_UNKNOWN, 0, "%u input events at focus changes or where records were dropped", m_excused);
		return true;
	}

private:
	struct SChange { uint64_t t_us; bool focus; };

	static void Put(SWaiting& w, uint64_t t)
	{
		++w.n;
		w.t_us = t;
	}
	bool Take(SWaiting& w, uint64_t t) const
	{
		if (!w.n || w.t_us > t || t - w.t_us > m_match_us) {
			w.n = 0;
			return false;
		}
		--w.n;
		return true;
	}
	bool Recent(uint64_t then, uint64_t t) const { return then && then <= t && t - then <= m_match_us; }

	// Receiver and focus changes up to t.
	void Changes(uint64_t t)
	{
		for (; m_change_at < m_changes.Count() && m_changes[m_change_at].t_us <= t; ++m_change_at) {
			const SChange& c = m_changes[m_change_at];
			m_changed = true;
			m_change_t = c.t_us;
			if (c.focus) {
				// The engine forgets every key when the window changes its focus (Xr_input.cpp OnAppActivate).
				m_focused = true;
				m_focus_t = c.t_us;
				memset(m_state, KEY_UNKNOWN, sizeof(m_state));
				memset(m_button, KEY_UNKNOWN, sizeof(m_button));
			}
		}
	}
	bool Near(uint64_t t, bool focus) const
	{
		if (focus ? m_focused && t >= m_focus_t && t - m_focus_t <= kSecondUs : m_changed && t >= m_change_t && t - m_change_t <= kSecondUs)
			return true;
		for (uint32_t i = m_change_at; i < m_changes.Count() && m_changes[i].t_us <= t + kSecondUs; ++i)
			if (!focus || m_changes[i].focus)
				return true;
			else if (i - m_change_at > 64)
				break;		// a crafted run of changes
		return false;
	}

	// A receiver change at t explains the presses of the second before it.
	void Accept(uint64_t t)
	{
		uint32_t n = m_pending.Count();
		while (n > m_pending_at && m_pending[n - 1] + kSecondUs >= t)
			--n;
		m_pending.Truncate(n);
	}

	void Masked(uint64_t t)
	{
		m_changed = true;
		m_change_t = t;
		Accept(t);
		// Which key it was is not known.
		memset(m_state, KEY_UNKNOWN, sizeof(m_state));
	}

	void Input(const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (h.seq != m_seq_input) {
			m_seq_input = h.seq;
			memset(&m_base, 0, sizeof(m_base));
			m_have_base = true;
		}
		if (type == INPUT_DEVICE) {
			SInputDeviceView v;
			if (!m_have_base || !Decode(body, n, m_base, v)) {
				m_have_base = false;
				return;
			}
			Advance(m_base, v);
			if (v.result) {
				// Lost items: the engine's state of the keys is what its items say, but which came is open.
				memset(v.device ? m_button : m_state, KEY_UNKNOWN, v.device ? sizeof(m_button) : sizeof(m_state));
			}
			SInputItem it;
			for (uint32_t i = 0; i < v.count && Item(v, i, it); ++i)
				Device(t, v.device, it);
		} else if (type == INPUT_DELIVERED) {
			SInputDelivered d;
			if (Decode(body, n, d))
				Delivered(t, d);
		} else if (type == INPUT_LEVEL) {
			SInputLevel l;
			if (Decode(body, n, l))
				Level(t, l);
		}
	}

	void Device(uint64_t t, uint8_t device, const SInputItem& it)
	{
		const uint32_t press = (it.data & 0x80) ? 1 : 0;
		if (device == 0) {
			if (it.offset == kMaskedKey)
				Masked(t);
			else if (it.offset < kKeys)
				m_state[it.offset] = press ? KEY_DOWN : KEY_UP;
			if (it.offset < kKeys) {
				Put(m_item[press][it.offset], t);
				m_item_keys[press][it.offset / 32] |= 1u << it.offset % 32;
			}
		} else if (it.offset == 0 || it.offset == 4) {
			m_move_item[0] = t + 1;
		} else if (it.offset == 8) {
			m_move_item[1] = t + 1;
		} else if (it.offset >= 12 && it.offset < 12 + kButtons) {
			m_button[it.offset - 12] = press ? KEY_DOWN : KEY_UP;
			Put(m_button_item[press][it.offset - 12], t);
		}
	}

	// Times below are kept plus one, so that 0 stands for "never".
	void Delivered(uint64_t t, const SInputDelivered& d)
	{
		bool ok = true;
		switch (d.kind) {
		case 0: case 1: {
			const uint32_t press = d.kind == 0 ? 1 : 0;
			if (d.key >= kKeys) {
				ok = false;
				break;
			}
			if (d.key == kMaskedKey) {
				Masked(t);
				// Any item of this direction may be the one: the newest poll's.
				ok = Take(m_item[press][kMaskedKey], t);
				// Only the keys that may have one: a key that has none is taken off the list.
				for (uint32_t i = 0; !ok && i < kKeys / 32; ++i)
					for (uint32_t bit = 0; !ok && m_item_keys[press][i] >> bit; ++bit)
						if (m_item_keys[press][i] >> bit & 1) {
							const uint32_t k = i * 32 + bit;
							ok = k != kMaskedKey && Take(m_item[press][k], t);
							if (!m_item[press][k].n || k == kMaskedKey)
								m_item_keys[press][i] &= ~(1u << bit);
							if (bit == 31)
								break;
						}
			} else {
				ok = Take(m_item[press][d.key], t) || Take(m_item[press][kMaskedKey], t);
				Put(m_out_key[press][d.key], t);
			}
			break;
		}
		case 2:
			if (d.key == kMaskedKey)
				m_hold_masked = t + 1;
			if (d.key >= kKeys || d.key == kMaskedKey)
				break;
			m_hold_key[d.key] = t + 1;
			if (m_state[d.key] == KEY_UP) {
				ok = false;
				m_state[d.key] = KEY_UNKNOWN;	// one event per key, not one per frame
			}
			break;
		case 3: case 4: {
			const uint32_t press = d.kind == 3 ? 1 : 0;
			ok = d.key < kButtons && Take(m_button_item[press][d.key], t);
			if (d.key < kButtons)
				Put(m_out_button[press][d.key], t);
			break;
		}
		case 5:
			if (d.key >= kButtons)
				break;
			m_hold_button[d.key] = t + 1;
			if (m_button[d.key] == KEY_UP) {
				ok = false;
				m_button[d.key] = KEY_UNKNOWN;
			}
			break;
		case 6: case 7:
			ok = Recent(m_move_item[d.kind - 6], t + 1);
			m_out_move[d.kind - 6] = t + 1;
			break;
		default:
			return;
		}
		++m_delivered;
		if (!ok)
			Bad(t, m_group_delivered);
	}

	void Level(uint64_t t, const SInputLevel& l)
	{
		// The level names the buttons MOUSE_1 to MOUSE_3 (xr_level_controller.h), CInput 0 to 2.
		const bool button = l.dik == 0x100 || l.dik == 0x200 || l.dik == 0x400;
		const uint32_t key = !button ? l.dik : l.dik == 0x100 ? 0 : l.dik == 0x200 ? 1 : 2;
		++m_received;
		if (l.kind <= 2)
			++m_keys;
		bool ok = true;
		switch (l.kind) {
		case 0:
			if (!button && key >= kKeys) {
				ok = false;
				break;
			}
			ok = Take(button ? m_out_button[1][key] : m_out_key[1][key], t);
			if (!ok && ((button ? m_button[key] : m_state[key]) == KEY_DOWN || Near(t, false)))
				ok = true;
			if (!ok) {
				// A change of the receiver may be written just behind it.
				if (!m_pending.Push(t, kMaxEvents))
					m_full = true;
				ok = true;
			}
			break;
		case 2:
			ok = (button || key < kKeys) && (Recent(button ? m_hold_button[key] : m_hold_key[key], t + 1) || (!button && Recent(m_hold_masked, t + 1)));
			break;
		case 3: case 4:
			ok = Recent(m_out_move[l.kind - 3], t + 1);
			break;
		default:
			break;
		}
		if (!ok)
			Bad(t, m_group_received);
		if (l.kind == 0 || l.kind == 2)
			for (const SActionBit& a : kActions)
				if (a.action == l.action) {
					const SAction x = { t, a.bit };
					if (!m_actions.Push(x, kMaxEvents))
						m_full = m_action_lost = true;
				}
	}

	void Bad(uint64_t t, uint32_t& count)
	{
		if (m_change_lost || Near(t, true)) {
			++m_excused;
			return;
		}
		if (!m_group_received && !m_group_delivered)
			m_group_t = t;
		++count;
	}

	// The end of a group: what it counted, and the presses that no change of the receiver explained within a second.
	void Close(bool gap, uint64_t t)
	{
		uint32_t at = m_pending_at;
		while (at < m_pending.Count() && (gap || t == ~0ull || m_pending[at] + kSecondUs < t))
			++at;
		const uint32_t old = at - m_pending_at;
		if (old) {
			if (gap) {
				m_excused += old;
			} else {
				First(m_pending[m_pending_at]);
				m_bad_received += old;
			}
			m_pending_at = at;
			// The rest moves to the front when it is the smaller part, so that a press is moved once on average.
			const uint32_t rest = m_pending.Count() - at;
			if (rest <= at) {
				for (uint32_t i = 0; i < rest; ++i)
					m_pending[i] = m_pending[at + i];
				m_pending.Truncate(rest);
				m_pending_at = 0;
			}
		}
		if (m_group_received || m_group_delivered) {
			if (gap) {
				m_excused += m_group_received + m_group_delivered;
			} else {
				First(m_group_t);
				m_bad_received += m_group_received;
				m_bad_delivered += m_group_delivered;
			}
		}
		m_group_received = m_group_delivered = 0;
		m_gap = false;
	}
	void First(uint64_t t)
	{
		if ((!m_bad_received && !m_bad_delivered) || t < m_bad_at)
			m_bad_at = t;
	}

	// The received keys up to t, as the last time of each movement bit.
	void Actions(uint64_t t)
	{
		for (; m_action_at < m_actions.Count() && m_actions[m_action_at].t_us <= t; ++m_action_at)
			for (uint32_t b = 0; b < kBits; ++b)
				if (m_actions[m_action_at].bit >> b & 1) {
					m_action_t[b] = m_actions[m_action_at].t_us;
					m_action_known[b] = true;
				}
	}

	void Actor(uint64_t t, const SActorRec& a)
	{
		Actions(t);
		const uint32_t flags = a.word[AW_FLAGS];
		if ((flags & (ACF_PRESENT | ACF_ALIVE | ACF_IN_HOLDER)) != (ACF_PRESENT | ACF_ALIVE)) {
			m_prev_known = false;
			return;
		}
		++m_actors;
		const uint32_t wish = a.word[AW_WISHFUL_STATE];
		// Without any key record the file says nothing about keys.
		if (m_prev_known && m_keys && !m_gap && !m_action_lost) {
			const uint32_t on = wish & ~m_prev_wish & kMoveBits;
			bool odd = false;
			for (uint32_t b = 0; b < kBits; ++b)
				odd = odd || ((on >> b & 1) && !(m_action_known[b] && m_action_t[b] + m_match_us >= m_prev_t));
			if (odd && !m_other++)
				m_other_at = t;
		}
		m_prev_known = true;
		m_prev_wish = wish;
		m_prev_t = t;
	}

	bool m_ready;
	uint64_t m_match_us;
	uint32_t m_seq_input;
	bool m_have_base;
	SInputBase m_base;
	uint32_t m_seq_actor;
	bool m_have_actor;
	SActorRec m_actor;
	uint32_t m_epoch;
	bool m_prev_known;
	uint64_t m_prev_t;
	uint32_t m_prev_wish;
	CVerifyArray<SChange> m_changes;
	uint32_t m_change_at;
	uint64_t m_change_t;
	bool m_changed;
	uint64_t m_focus_t;
	bool m_focused;
	bool m_gap;
	uint8_t m_state[kKeys], m_button[kButtons];			// EKeyState, by the device records
	SWaiting m_item[2][kKeys], m_button_item[2][kButtons];	// [press]: device items not delivered yet
	uint32_t m_item_keys[2][kKeys / 32];					// a bit for every key with items in m_item
	uint64_t m_move_item[2];								// move, wheel
	SWaiting m_out_key[2][kKeys], m_out_button[2][kButtons];	// delivered events the level did not receive yet
	uint64_t m_out_move[2];
	uint64_t m_hold_masked;				// of a key that the recorder masked
	uint64_t m_hold_key[kKeys], m_hold_button[kButtons];
	CVerifyArray<uint64_t> m_pending;		// presses without a delivered one, waiting for a change of the receiver
	uint32_t m_pending_at = 0;				// the first that still waits
	uint32_t m_received, m_keys, m_delivered;
	uint32_t m_group_received, m_group_delivered;
	uint64_t m_group_t;
	uint32_t m_bad_received, m_bad_delivered;
	uint64_t m_bad_at;
	uint32_t m_excused;
	CVerifyArray<SAction> m_actions;		// of the open group
	uint32_t m_action_at;
	uint64_t m_action_t[kBits];
	bool m_action_known[kBits];
	uint32_t m_other;
	uint64_t m_other_at;
	uint32_t m_actors;
	bool m_full;
	bool m_change_lost = false;		// a change of the receiver found no room: any later event may stand beside one
	bool m_action_lost = false;		// an action of the open group found none: movement may have had its key
};

}	// namespace

IRule* MakeRuleX04() { return new (std::nothrow) CRuleX04; }

}	// namespace srmd
