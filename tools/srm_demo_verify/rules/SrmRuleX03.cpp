// X3 (F.6): every turn of the view by the mouse has the mouse behind it. One MouseUpdate of the engine gives, one after
// the other in one thread: the device records of the poll (hook 11, DEVICE), one DELIVERED move with their sum (hook 12),
// the move as the level received it (hook 13, LEVEL) and the turn of the camera (hook 34, LOOK). So for every LOOK
//
//   (a) its counts are those of the LEVEL move, of the DELIVERED move and of the newest poll before it;
//   (b) yaw turns by dx x scale_x and pitch by dy x scale_y, as the camera does it (CameraFirstEye.cpp Move), up to a
//       limit. The pitch limits are fixed per camera: a shorter turn in the right direction is accepted when it ends at
//       one of a few angles (x3_pitch_limits) that shortened turns of the take ended at before. The yaw is limited only on a ladder
//       (ActorCameras.cpp cam_SetLadder): a shorter turn is accepted while the actor climbs, or when no actor record says.
//
// A LOOK that breaks (a) or (b) is a finding. Not judged: LOOKs within a second of a FOCUS record (the device is
// acquired again), in a group that lost records, and the whole input chain of a take that carries the TAS mark (the
// tools turn the view through the same function).
//
// Listed: the view angles change between the records that know them (two ACTOR samples, two LOOKs, or one of each).
// Keyboard look, a vehicle, a turret, recoil, a script and a ladder do that in honest play ("other writer").

#include <math.h>

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kMaxLooks = 1u << 17, kMaxFocus = 1u << 16, kLimits = 64, kLevelMove = 3, kDeliveredMove = 6, kClimb = 1u << 11 };
const uint64_t kFocusUs = 1000000, kClimbUs = 500000;
const double kTurn = 6.283185307179586;

struct SMove { uint64_t t_us; int32_t dx, dy; bool known; };
struct SLookAt { uint64_t t_us; SInputLook v; };

// The difference of two angles without whole turns, -pi to pi. A crafted take holds any float: no loop over the turns.
double Wrapped(double a, double b)
{
	double d = a - b;
	if (d > 1e6 || d < -1e6)
		return 1e6;
	return d - kTurn * floor(d / kTurn + 0.5);
}

// What float arithmetic leaves open at an angle of this size.
double Rounding(double a, double b) { return 1e-5 + 1e-6 * (RuleAbs(a) + RuleAbs(b)); }

class CRuleX03 : public IRule
{
public:
	CRuleX03()
		: m_ready(false), m_match_us(0), m_seq_input(~0u), m_have_base(false), m_seq_actor(~0u), m_have_actor(false),
		m_epoch(~0u), m_focus_at(0), m_gap(false), m_looks_seen(0), m_group_bad(0), m_group_at(0), m_bad(0), m_bad_at(0),
		m_excused(0), m_turns(0), m_turns_at(0), m_limit_count(0), m_limits(0), m_have_angles(false), m_yaw(0), m_pitch(0), m_other(0),
		m_other_at(0), m_other_last(0), m_actors(0), m_climb_at(0), m_climbed(false), m_full(false)
	{
		memset(&m_poll, 0, sizeof(m_poll));
		memset(&m_delivered, 0, sizeof(m_delivered));
		memset(&m_level, 0, sizeof(m_level));
		memset(&m_base, 0, sizeof(m_base));
		memset(&m_actor, 0, sizeof(m_actor));
		memset(m_limit, 0, sizeof(m_limit));
	}

	uint64_t Streams() const override
	{
		return (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_INPUT) | (uint64_t(1) << BT_ACTOR);
	}

	// The blocks of a group come as EVT, INPUT, ACTOR: the focus records are known when the input comes, and the looks
	// wait for the actor samples among them.
	void Record(const STakeFacts& f, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (!m_ready) {
			m_ready = true;
			const int64_t ms = f.policy->LimitMicro("x3_match_ms", 100000000);
			m_match_us = ms > 0 ? uint64_t(ms / 1000) : 0;
			const int64_t limits = f.policy->LimitMicro("x3_pitch_limits", 8000000) / 1000000;
			m_limit_count = limits < 0 ? 0 : limits > kLimits ? uint32_t(kLimits) : uint32_t(limits);
		}
		if (h.flags & BF_GAP)
			m_gap = true;
		if (h.epoch != m_epoch) {
			m_epoch = h.epoch;
			m_have_angles = false;
			m_poll.known = m_delivered.known = m_level.known = false;
		}
		if (h.type == BT_EVT) {
			if (type == EVT_GAP)
				m_gap = true;
			else if (type == EVT_FOCUS && !m_focus.Push(t, kMaxFocus))
				m_full = m_focus_lost = true;
		} else if (h.type == BT_INPUT) {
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
			Looks(t);
			Actor(t, a);
		}
	}

	void Seal(const STakeFacts&, const SSealPayload&) override
	{
		Looks(~0ull);
		m_looks.Truncate(0);
		m_look_next = 0;
		if (m_look_lost)
			m_have_angles = false;		// the last known ones may be older than looks that found no room
		m_look_lost = false;
		if (m_gap) {
			m_excused += m_group_bad;
		} else if (m_group_bad) {
			if (!m_bad)
				m_bad_at = m_group_at;
			m_bad += m_group_bad;
		}
		m_group_bad = 0;
		m_gap = false;
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		char a[32], b[32];
		if (m_other) {
			FormatDemoTime(m_other_at, true, a, sizeof(a));
			FormatDemoTime(m_other_last, true, b, sizeof(b));
			out.Add("X3", VR_LISTED, m_other_at, "other writer of the view angles in %u frames, first at %s, last at %s", m_other, a, b);
		}
		if (m_full)
			out.Add("X3", VR_UNKNOWN, 0, "too many look or focus records; some were not looked at");
		if (!m_looks_seen) {
			out.Add("X3", VR_UNKNOWN, 0, "no mouse look records");
			return true;
		}
		const bool marked = RuleTools(f) != 0;
		if (m_bad) {
			FormatDemoTime(m_bad_at, true, a, sizeof(a));
			out.Add("X3", marked ? VR_PASS : VR_FINDING, m_bad_at, "%u of %u mouse looks without the same counts from the device%s, first at %s",
				m_bad, m_looks_seen, marked ? " in a take with the TAS mark" : "", a);
		}
		if (m_turns) {
			FormatDemoTime(m_turns_at, true, a, sizeof(a));
			out.Add("X3", marked ? VR_PASS : VR_FINDING, m_turns_at, "%u of %u mouse looks turn by another angle than their counts%s, first at %s",
				m_turns, m_looks_seen, marked ? " in a take with the TAS mark" : "", a);
		}
		if (!m_bad && !m_turns)
			out.Add("X3", VR_PASS, 0, "%u mouse looks follow the counts of the device", m_looks_seen - m_excused);
		if (m_excused)
			out.Add("X3", VR_UNKNOWN, 0, "%u mouse looks at focus changes or where records were dropped", m_excused);
		return true;
	}

private:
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
			if (v.device != 1)
				return;
			// A long poll is several records of one time.
			if (!m_poll.known || m_poll.t_us != t) {
				m_poll.t_us = t;
				m_poll.dx = m_poll.dy = 0;
				m_poll.known = true;
			}
			SInputItem it;
			for (uint32_t i = 0; i < v.count && Item(v, i, it); ++i) {
				// The engine adds DWORDs.
				if (it.offset == 0)
					m_poll.dx = int32_t(uint32_t(m_poll.dx) + uint32_t(it.data));
				else if (it.offset == 4)
					m_poll.dy = int32_t(uint32_t(m_poll.dy) + uint32_t(it.data));
			}
		} else if (type == INPUT_DELIVERED) {
			SInputDelivered d;
			if (Decode(body, n, d) && d.kind == kDeliveredMove) {
				const SMove m = { t, d.dx, d.dy, true };
				m_delivered = m;
			}
		} else if (type == INPUT_LEVEL) {
			SInputLevel l;
			if (Decode(body, n, l) && l.kind == kLevelMove) {
				const SMove m = { t, l.dx, l.dy, true };
				m_level = m;
			}
		} else if (type == INPUT_LOOK) {
			SLookAt l;
			l.t_us = t;
			if (!Decode(body, n, l.v))
				return;
			++m_looks_seen;
			const bool chain = Same(m_poll, l) && Same(m_delivered, l) && Same(m_level, l);
			// One move turns the view once.
			m_poll.known = m_delivered.known = m_level.known = false;
			if (!chain) {
				if (Focus(t)) {
					++m_excused;
				} else if (!m_group_bad++) {
					m_group_at = t;
				}
			}
			if (!m_looks.Push(l, kMaxLooks))
				m_full = m_look_lost = true;
		}
	}

	bool Same(const SMove& m, const SLookAt& l) const
	{
		return m.known && m.dx == l.v.dx && m.dy == l.v.dy && m.t_us <= l.t_us && l.t_us - m.t_us <= m_match_us;
	}

	// A FOCUS record within a second of t, before or behind it. The times asked for never run backwards by much.
	bool Focus(uint64_t t)
	{
		if (m_focus_lost)
			return true;
		while (m_focus_at < m_focus.Count() && m_focus[m_focus_at] <= t)
			++m_focus_at;
		return (m_focus_at && t - m_focus[m_focus_at - 1] <= kFocusUs && t >= m_focus[m_focus_at - 1])
			|| (m_focus_at < m_focus.Count() && m_focus[m_focus_at] - t <= kFocusUs);
	}

	// The looks of the group up to 'until', in their place between the actor samples.
	void Looks(uint64_t until)
	{
		for (; m_look_next < m_looks.Count() && m_looks[m_look_next].t_us <= until; ++m_look_next) {
			const SLookAt& l = m_looks[m_look_next];
			Known(l.t_us, l.v.yaw0, l.v.pitch0);
			m_yaw = l.v.yaw1;
			m_pitch = l.v.pitch1;
			const bool climbing = !m_actors || (m_climbed && l.t_us >= m_climb_at && l.t_us - m_climb_at <= kClimbUs);
			const bool yaw = Turn(l.v.yaw0, l.v.yaw1, double(l.v.dx) * l.v.scale_x, climbing, false);
			const bool pitch = Turn(l.v.pitch0, l.v.pitch1, double(l.v.dy) * l.v.scale_y, false, true);
			if ((!yaw || !pitch) && !m_turns++)
				m_turns_at = l.t_us;
		}
	}

	// The turn from a to b follows 'want'. Shorter in the same direction: at a limit.
	bool Turn(double a, double b, double want, bool free_limit, bool fixed_limit)
	{
		const double tolerance = Rounding(a, b) + 1e-3 * RuleAbs(want);
		const double got = b - a;
		if (RuleAbs(Wrapped(got, want)) <= tolerance)
			return true;
		// The camera takes whole turns off a pitch before it turns it, so a limit is judged without them; a pitch that an
		// effect pushed over its limit comes back from the other side.
		const double turned = Wrapped(b, a);
		for (uint32_t i = 0; fixed_limit && i < m_limits; ++i)
			if (RuleAbs(m_limit[i] - b) <= Rounding(b, b))
				return true;
		if (want > 0 ? turned < -tolerance || turned > want : turned > tolerance || turned < want)
			return false;
		if (free_limit)
			return true;
		if (!fixed_limit || m_limits >= m_limit_count)
			return false;
		m_limit[m_limits++] = b;
		return true;
	}

	void Actor(uint64_t t, const SActorRec& a)
	{
		if (!(a.word[AW_FLAGS] & ACF_PRESENT)) {
			m_have_angles = false;
			return;
		}
		++m_actors;
		if (a.word[AW_REAL_STATE] & kClimb) {
			m_climbed = true;
			m_climb_at = t;
		}
		const double yaw = BitsFloat(a.word[AW_YAW]), pitch = BitsFloat(a.word[AW_PITCH]);
		Known(t, yaw, pitch);
		m_yaw = yaw;
		m_pitch = pitch;
		m_have_angles = true;
	}

	// The angles at t against the ones known before.
	void Known(uint64_t t, double yaw, double pitch)
	{
		if (m_have_angles && !m_look_lost && (RuleAbs(Wrapped(yaw, m_yaw)) > Rounding(yaw, m_yaw) || RuleAbs(Wrapped(pitch, m_pitch)) > Rounding(pitch, m_pitch))) {
			if (!m_other++)
				m_other_at = t;
			m_other_last = t;
		}
		m_have_angles = true;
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
	CVerifyArray<uint64_t> m_focus;
	uint32_t m_focus_at;
	bool m_gap;
	SMove m_poll, m_delivered, m_level;
	CVerifyArray<SLookAt> m_looks;		// of the open group
	uint32_t m_look_next = 0;
	uint32_t m_looks_seen;
	uint32_t m_group_bad;
	uint64_t m_group_at;
	uint32_t m_bad;
	uint64_t m_bad_at;
	uint32_t m_excused;
	uint32_t m_turns;
	uint64_t m_turns_at;
	double m_limit[kLimits];
	uint32_t m_limit_count;				// how many the policy accepts
	uint32_t m_limits;
	bool m_have_angles;
	double m_yaw, m_pitch;
	uint32_t m_other;
	uint64_t m_other_at, m_other_last;
	uint32_t m_actors;
	uint64_t m_climb_at;
	bool m_climbed;
	bool m_full;
	bool m_focus_lost = false;			// a focus record found no room: any later look may stand beside one
	bool m_look_lost = false;			// a look of the open group found none
};

}	// namespace

IRule* MakeRuleX03() { return new (std::nothrow) CRuleX03; }

}	// namespace srmd
