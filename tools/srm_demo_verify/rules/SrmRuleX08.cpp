// X8 (F.6): every value change that the variable scan saw has a command behind it. The recorder writes the value of
// every console command at the take start and every epoch (CVARSNAP), and a CVAR record when the scan finds a value
// changed (the watch list every frame, the others round robin). Each executed command is a CMD record, written
// before the command runs. So a change of a value between two records of it needs an executed CMD of that command
// between them, or a known engine writer: a change in memory has neither.
//
// The watch list is the command list of policy/cvars.txt: a change there without a command is a finding; any other
// change without a command is listed (the game writes some values itself). cvars.txt also names the allowed values
// of each watched command; a value outside them is listed with the first time it was seen, also when a command set
// it: the command log shows it, and the reader should see it.
//
// One command changes the values of other commands: srm_pure switches a whole table of them, and gives them back. Its executed
// record counts as the command of every variable, for the next change of each. The scan needs some frames until it has looked at
// all of them (16 per frame, SrmHooks.cpp), so that holds for a sixteenth of the commands of the largest CVARSNAP so far and 60 more frames.
// A command that switches nothing explains nothing: the recorded value of srm_pure has to change in the same frames behind it, and
// such a change belongs to the last command in front of it. The frames of a group stand behind its EVT records, and the value may
// come later than the changes: these wait for the seal of their group, or until the frames are over.
//
// A record that repeats the value known before is no change (the scan's first look after a snapshot does that). A
// change in a stretch in which records were dropped (EVT GAP) or a block cannot be read is unknown: its command may be among them.
//
// The work for a file grows with its records alone. For a change the newest command recorded in front of it decides, because no older one
// that switched something has a longer window: it is looked at when its group ends, and once more when that command was still open then.
// Names are found by halving in a sorted list, once per dictionary id.

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kMaxVars = 4096, kNoPlace = 0xFFFF, kMaxLines = 8, kScanPerFrame = 16, kMoreFrames = 60, kMaxSnap = 8192, kMaxWindow = kMaxSnap / kScanPerFrame + kMoreFrames,
	kKeptFrames = 2 * (kMaxWindow + 1) };

const char kSwitch[] = "srm_pure";

// Known engine writers: a value that the game changes itself, and the EVT record that shows it.
struct SWriter { const char* command; uint8_t record; };
const SWriter kWriters[] = {
	{ "time_factor", EVT_TIMEFACTOR },	// game_base.cpp:242, 249: console, numpad keys and scripts (hook 19)
};
enum { kWriterCount = sizeof(kWriters) / sizeof(kWriters[0]) };

struct SVar
{
	char name[kPolicyName];
	uint32_t status;			// dict text of the last known value, 0: none yet
	uint64_t t_value;			// when it was known
	uint64_t t_cmd;				// the last executed command of this name
	bool has_cmd;
	uint64_t t_writer;			// the last record of its known writer
	bool has_writer;
	uint32_t switched;			// number of the switch that explained a change of it last, 0: none
	uint32_t bad;				// blocks that could not be read up to the last known value
	bool flagged;				// a value outside the allowed ones was listed
	bool told;					// its name was put into the list of other changes, or found no room there
	int watch;					// index in cvars.txt, -1: not watched
};

class CRuleX08 : public IRule
{
public:
	CRuleX08()
		: m_dict((1u << DK_COMMAND) | (1u << DK_TEXT)), m_t_gap(0), m_has_gap(false), m_records(0), m_changes(0),
		m_excused(0), m_findings(0), m_other(0), m_unknown(0), m_cut(0), m_unread(0), m_bad(0), m_full(false), m_no_room(false), m_policy(0), m_number(0), m_snap(0), m_kept(0), m_asked(0), m_looked(0)
	{
		// Without a line a finding would be gone and nobody would know. They are few: kMaxLines findings, and one line for each watched name.
		m_lines.NoBudget();
		m_other_names[0] = 0;
		for (uint16_t& at : m_writer)
			at = 0;
	}

	uint64_t Streams() const override { return (uint64_t(1) << BT_DICT) | (uint64_t(1) << BT_EVT) | (uint64_t(1) << BT_FRAME); }

	void Record(const STakeFacts& f, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		m_policy = f.policy;
		m_bad = f.bad_blocks;
		if (h.type == BT_DICT) {
			m_dict.Record(type, body, n);
			return;
		}
		if (h.type == BT_FRAME) {
			if (type == FRAME_F && m_switches.Count() && !m_frames.Push(t, 1u << 20))
				m_no_room = true;
			return;
		}
		switch (type) {
		case EVT_CMD: {
			SEvtCmd c;
			if (Decode(body, n, c) && c.enabled) {
				SVar* v = Var(c.name);
				m_lost_cmd = m_lost_cmd || (!v && m_dict.Refused(c.name));
				if (v) {
					v->t_cmd = t;
					v->has_cmd = true;
				}
				// Without an argument it only prints its state.
				if (v && c.args && IsSwitch(*v)) {
					const SSwitch s = { t, 0, m_snap / kScanPerFrame + kMoreFrames, ++m_number, SW_NO_VALUE };
					if (!m_switches.Push(s, 1u << 20))
						m_no_room = m_lost_cmd = true;
				}
			}
			break;
		}
		case EVT_CVAR: {
			SEvtCvar c;
			if (Decode(body, n, c))
				Value(t, c.name, c.status);
			break;
		}
		case EVT_CVARSNAP: {
			SEvtCvarSnapView v;
			if (Decode(body, n, v)) {
				const uint32_t count = v.count < kMaxSnap ? v.count : uint32_t(kMaxSnap);
				if (m_snap < count)			// the console loses no commands, so a later window is never shorter
					m_snap = count;
				SCvarItem item;
				for (uint32_t i = 0; i < v.count && Item(v, i, item); ++i)
					Value(t, item.name, item.status);
			}
			break;
		}
		case EVT_GAP:
			m_t_gap = t;
			m_has_gap = true;
			break;
		default:
			for (size_t i = 0; i < kWriterCount; ++i) {
				if (kWriters[i].record != type || !m_writer[i])
					continue;
				SVar& v = m_vars[m_writer[i] - 1];
				v.t_writer = t;
				v.has_writer = true;
			}
			break;
		}
	}

	void Seal(const STakeFacts& f, const SSealPayload&) override
	{
		m_bad = f.bad_blocks;
		// The commands since the last seal, and the one that still waited then. Those that switched nothing go.
		uint32_t kept = m_kept;
		for (uint32_t i = m_kept; i < m_switches.Count(); ++i) {
			SSwitch s = m_switches[i];
			if (s.state == SW_VALUE)
				s.state = Frames(s.t, s.t_value) <= s.window ? SW_SWITCHED : SW_NOTHING;
			else if (s.state == SW_NO_VALUE && (i + 1 < m_switches.Count() || Frames(s.t, ~0ull) > s.window))
				s.state = SW_NOTHING;		// the value belongs to a later command, or its frames are over
			if (s.state != SW_NOTHING)
				m_switches[kept++] = s;
		}
		m_switches.Truncate(kept);
		const bool open = kept && m_switches[kept - 1].state == SW_NO_VALUE;
		m_kept = open ? kept - 1 : kept;
		// The changes that waited for that same command before go on waiting without another look.
		const uint32_t open_number = open ? m_switches[kept - 1].number : 0;
		uint32_t left = open && open_number == m_asked ? m_looked : 0;
		for (uint32_t i = left; i < m_waiting.Count(); ++i) {
			const SWaiting w = m_waiting[i];
			SVar& v = m_vars[w.var];
			const SSwitch* const by = Switch(w, v.switched);
			if (!by)
				Unexplained(v, w.t_us, w.status, Lost(w), Unread(w));
			else if (by->state == SW_NO_VALUE)
				m_waiting[left++] = w;
			else {
				v.switched = by->number;
				++m_excused;
			}
		}
		m_waiting.Truncate(left);
		m_looked = left;
		m_asked = open_number;
		// A change waits for no more than the frames of the longest window, and it lies within as many of its command. When the command is
		// older than the frames that are kept, more of them stand between the two than any window has.
		const uint32_t n = m_frames.Count();
		if (n > kKeptFrames) {
			const uint32_t from = n - kKeptFrames;
			for (uint32_t i = from; i < n; ++i)
				m_frames[i - from] = m_frames[i];
			m_frames.Truncate(kKeptFrames);
		}
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		m_bad = f.bad_blocks;
		// What still waits has no value of srm_pure behind it. The recorder looks at that value in every frame, and once more at the end
		// of a take, so only a file that was cut right there says nothing about it.
		for (uint32_t i = 0; i < m_waiting.Count(); ++i) {
			const SWaiting& w = m_waiting[i];
			if (f.has_end || Frames(w.t_us, ~0ull))
				Unexplained(m_vars[w.var], w.t_us, w.status, Lost(w), Unread(w));
			else
				++m_cut;
		}
		m_waiting.Truncate(0);
		m_dict.Told("X8", out);
		if (!m_records) {
			out.Add("X8", VR_UNKNOWN, 0, "no variable records");
			return true;
		}
		for (uint32_t i = 0; i < m_lines.Count(); ++i)
			out.Add("X8", m_lines[i].result, m_lines[i].t_us, "%s", m_lines[i].text);
		if (m_findings > kMaxLines)
			out.Add("X8", VR_FINDING, 0, "%u more watched values changed without a command", m_findings - kMaxLines);
		if (m_other)
			out.Add("X8", VR_LISTED, 0, "%u other values changed without a command: %s", m_other, m_other_names);
		if (m_unknown)
			out.Add("X8", VR_UNKNOWN, 0, "%u value changes where records were dropped", m_unknown);
		if (m_unjudged)
			out.Add("X8", VR_UNKNOWN, 0, "%u value changes behind commands that this program had no room for", m_unjudged);
		if (m_unread)
			out.Add("X8", VR_UNKNOWN, 0, "%u value changes where blocks cannot be read", m_unread);
		if (m_cut)
			out.Add("X8", VR_UNKNOWN, 0, "%u value changes behind srm_pure, whose own value the file does not hold any more", m_cut);
		if (m_full)
			out.Add("X8", VR_UNKNOWN, 0, "more than %u commands; the rest was not followed", m_vars.Count());
		if (m_no_room)
			out.Add("X8", VR_UNKNOWN, 0, "too many commands, changes or frames behind srm_pure; the rest was not followed");
		if (!m_findings)
			out.Add("X8", VR_PASS, 0, "%u values recorded, %u changes, %u of them after their command or writer", m_records,
				m_changes, m_excused);
		return true;
	}

private:
	// An executed command of srm_pure. The numbers count from 1.
	enum ESwitch {
		SW_NO_VALUE,				// srm_pure has not changed since
		SW_VALUE,					// it has, at t_value; the frames of that group are not known yet
		SW_SWITCHED,				// in time: this command explains changes
		SW_NOTHING					// not in time
	};
	struct SSwitch { uint64_t t, t_value; uint32_t window, number; ESwitch state; };	// window: frames in which its changes show
	// A change behind such a command, until it is known what that did. t_before: when the value before was known; number: of the last
	// command in front of it. A later one of the same time does not explain it.
	struct SWaiting { uint64_t t_us, t_before; uint32_t var, status, bad, number; bool gap, unread; };

	static bool IsSwitch(const SVar& v) { return RuleSameName(v.name, strlen(v.name), kSwitch, sizeof(kSwitch) - 1); }

	// The order of m_sorted: without regard to case, as RuleSameName. name: of n bytes, without a terminator.
	static int Compare(const char* a, const char* name, size_t n)
	{
		for (size_t i = 0; i < n; ++i) {
			const int x = Lower(a[i]), y = Lower(name[i]);		// a shorter 'a' ends with its 0, which no name holds
			if (x != y)
				return x - y;
		}
		return a[n] ? 1 : 0;
	}
	static int Lower(char c) { return uint8_t(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); }

	// The first place in m_sorted whose name is not below this one. found: it is this one.
	uint32_t Place(const char* name, size_t n, bool& found) const
	{
		found = false;
		uint32_t lo = 0, hi = m_sorted.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			const int c = Compare(m_vars[m_sorted[mid]].name, name, n);
			if (c < 0) {
				lo = mid + 1;
			} else {
				hi = mid;
				found = found || !c;
			}
		}
		return lo;
	}

	// The variable of a command name id; it is made at the first sight of the name. NULL: unknown id, or no place for it.
	SVar* Var(uint32_t id)
	{
		if (id < m_by_id.Count() && m_by_id[id])
			return m_by_id[id] == kNoPlace ? 0 : &m_vars[m_by_id[id] - 1];
		uint32_t n = 0;
		const char* s = m_dict.Find(id, DK_COMMAND, n);
		if (!s || n >= kPolicyName)
			return 0;
		bool found = false;
		const uint32_t at = Place(s, n, found);
		SVar* const v = found ? &m_vars[m_sorted[at]] : Make(s, n, at);
		while (m_by_id.Count() <= id && m_by_id.Push(0, kMaxDictId + 1)) {}
		if (id < m_by_id.Count())
			m_by_id[id] = v ? uint16_t(v - &m_vars[0] + 1) : uint16_t(kNoPlace);
		return v;
	}

	// at: its place in m_sorted.
	SVar* Make(const char* s, uint32_t n, uint32_t at)
	{
		// The place in the order first: without a variable behind it, it is taken back.
		if (m_full || m_vars.Count() >= kMaxVars || !m_sorted.Push(0, kMaxVars)) {
			m_full = true;
			return 0;
		}
		SVar x = {};
		memcpy(x.name, s, n);
		x.name[n] = 0;
		x.watch = -1;
		for (uint32_t i = 0; m_policy && i < m_policy->Cvars(); ++i)
			if (RuleSameName(m_policy->Cvar(i).name, strlen(m_policy->Cvar(i).name), s, n))
				x.watch = int(i);
		if (!m_vars.Push(x, kMaxVars)) {
			m_sorted.Truncate(m_sorted.Count() - 1);
			m_full = true;
			return 0;
		}
		const uint32_t var = m_vars.Count() - 1;
		for (uint32_t i = var; i > at; --i)
			m_sorted[i] = m_sorted[i - 1];
		m_sorted[at] = uint16_t(var);
		for (size_t i = 0; i < kWriterCount; ++i)
			if (RuleSameName(kWriters[i].command, strlen(kWriters[i].command), s, n))
				m_writer[i] = uint16_t(var + 1);
		return &m_vars[var];
	}

	bool SameText(uint32_t a, uint32_t b) const
	{
		if (a == b)
			return true;
		uint32_t na = 0, nb = 0;
		const char* sa = m_dict.Find(a, DK_TEXT, na);
		const char* sb = m_dict.Find(b, DK_TEXT, nb);
		return sa && sb && na == nb && memcmp(sa, sb, na) == 0;
	}

	void Value(uint64_t t, uint32_t name, uint32_t status)
	{
		++m_records;
		SVar* v = Var(name);
		if (!v)
			return;
		if (m_dict.Refused(status)) {
			v->status = 0;
			v->t_value = t;
			v->bad = m_bad;
			return;
		}
		if (v->watch >= 0 && !v->flagged && v->status != status && !AllowedBefore(*v, status)) {
			char text[kPolicyName], at[32];
			m_dict.Text(status, DK_TEXT, text, sizeof(text));
			if (Allowed(m_policy->Cvar(uint32_t(v->watch)), text)) {
				if (status < m_allowed.Count())
					m_allowed[status] = uint16_t(v - &m_vars[0] + 1);
			} else {
				v->flagged = true;
				FormatDemoTime(t, true, at, sizeof(at));
				Line(VR_LISTED, t, "%s is %s at %s, outside the allowed values of cvars.txt", v->name, text, at);
			}
		}
		if (v->status && !SameText(v->status, status)) {
			++m_changes;
			if (m_switches.Count() && IsSwitch(*v) && m_switches[m_switches.Count() - 1].state == SW_NO_VALUE) {
				m_switches[m_switches.Count() - 1].state = SW_VALUE;
				m_switches[m_switches.Count() - 1].t_value = t;
			}
			const bool cmd = v->has_cmd && v->t_cmd >= v->t_value && v->t_cmd <= t;
			const bool writer = v->has_writer && v->t_writer >= v->t_value && v->t_writer <= t;
			const bool gap = m_has_gap && m_t_gap >= v->t_value && m_t_gap <= t, unread = m_bad != v->bad;
			if (cmd || writer) {
				++m_excused;
			} else if (m_switches.Count() && m_switches[m_switches.Count() - 1].t >= v->t_value) {
				const SWaiting w = { t, v->t_value, uint32_t(v - &m_vars[0]), status, m_bad, m_number, gap, unread };
				if (!m_waiting.Push(w, 1u << 20))
					m_no_room = true;
			} else {
				Unexplained(*v, t, status, gap, unread);
			}
		}
		v->status = status;
		v->t_value = t;
		v->bad = m_bad;
	}

	// The text was found to be allowed for this variable, the last time that somebody asked for the text.
	bool AllowedBefore(const SVar& v, uint32_t status)
	{
		while (m_allowed.Count() <= status && m_allowed.Push(0, kMaxDictId + 1)) {}
		return status < m_allowed.Count() && m_allowed[status] == uint32_t(&v - &m_vars[0]) + 1;
	}

	// A change that no command and no writer explains; 'gap': records were dropped before it; 'unread': a block could not be read.
	void Unexplained(SVar& v, uint64_t t, uint32_t status, bool gap, bool unread)
	{
		if (gap) {
			++m_unknown;
		} else if (unread) {
			++m_unread;
		} else if (m_lost_cmd) {
			++m_unjudged;
		} else if (v.watch >= 0) {
			if (++m_findings > kMaxLines)
				return;
			char at[32], text[kPolicyName];
			m_dict.Text(status, DK_TEXT, text, sizeof(text));
			FormatDemoTime(t, true, at, sizeof(at));
			Line(VR_FINDING, t, "%s changed to %s without a command at %s", v.name, text, at);
		} else {
			++m_other;
			if (v.told)
				return;
			v.told = true;
			const size_t used = strlen(m_other_names), add = strlen(v.name);
			if (!Named(v.name) && used + add + 3 < sizeof(m_other_names))
				snprintf(m_other_names + used, sizeof(m_other_names) - used, "%s%s", used ? ", " : "", v.name);
		}
	}

	// The command of srm_pure that explains a change, or that may still do so, among those that are kept. used: the number of the last
	// one that explained a change of the same variable.
	const SSwitch* Switch(const SWaiting& w, uint32_t used) const
	{
		uint32_t lo = 0, hi = m_switches.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (m_switches[mid].number <= w.number)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (!lo)
			return 0;
		const SSwitch& s = m_switches[lo - 1];
		return s.number > used && s.t >= w.t_before && Frames(s.t, w.t_us) <= s.window ? &s : 0;
	}

	// Records were dropped before the change, or behind it: the value of srm_pure may be among them.
	bool Lost(const SWaiting& w) const { return w.gap || (m_has_gap && m_t_gap >= w.t_us); }
	bool Unread(const SWaiting& w) const { return w.unread || m_bad != w.bad; }

	// Frames behind t0 up to t1, of those that are kept.
	uint32_t Frames(uint64_t t0, uint64_t t1) const { return Upto(t1) - Upto(t0); }
	uint32_t Upto(uint64_t t) const
	{
		uint32_t lo = 0, hi = m_frames.Count();
		while (lo < hi) {
			const uint32_t mid = lo + (hi - lo) / 2;
			if (m_frames[mid] <= t)
				lo = mid + 1;
			else
				hi = mid;
		}
		return lo;
	}

	// The name is in the list of other changes already ("fov" is not "hud_fov").
	bool Named(const char* name) const
	{
		const size_t n = strlen(name);
		for (const char* p = m_other_names; *p;) {
			const char* e = strstr(p, ", ");
			const size_t len = e ? size_t(e - p) : strlen(p);
			if (len == n && memcmp(p, name, n) == 0)
				return true;
			if (!e)
				break;
			p = e + 2;
		}
		return false;
	}

	// The value against the allowed values of one cvars.txt line: as numbers when both read as decimals (the game
	// writes "100.00000" for 100), else as text without regard to case. A line without values allows any.
	static bool Allowed(const SPolicyCvar& c, const char* value)
	{
		if (!c.values)
			return true;
		int64_t v = 0;
		const bool number = PolicyMicro(value, v);
		for (uint32_t i = 0; i < c.values; ++i) {
			int64_t a = 0;
			if (number && PolicyMicro(c.value[i], a)) {
				if (a == v)
					return true;
			} else if (RuleSameName(c.value[i], strlen(c.value[i]), value, strlen(value))) {
				return true;
			}
		}
		return false;
	}

	struct SLine { int result; uint64_t t_us; char text[192]; };
	void Line(int result, uint64_t t, const char* format, ...)
	{
		SLine l;
		l.result = result;
		l.t_us = t;
		va_list args;
		va_start(args, format);
		if (vsnprintf(l.text, sizeof(l.text), format, args) < 0)
			l.text[0] = 0;
		va_end(args);
		m_lines.Push(l, 1024);
	}

	CRuleDict m_dict;
	CVerifyArray<SVar> m_vars;
	CVerifyArray<uint16_t> m_sorted;	// places in m_vars, in the order of the names
	CVerifyArray<uint16_t> m_allowed;	// place in m_vars + 1 of the last variable for which a text id was found to be allowed
	CVerifyArray<uint16_t> m_by_id;	// place in m_vars + 1 of a name id, 0: not looked up yet, kNoPlace: the list was full
	uint16_t m_writer[kWriterCount];	// place in m_vars + 1 of the command of each known writer, 0: not seen yet
	CVerifyArray<SLine> m_lines;
	uint64_t m_t_gap;
	bool m_has_gap;
	uint32_t m_records, m_changes, m_excused, m_findings, m_other, m_unknown, m_cut, m_unread;
	uint32_t m_bad;				// blocks that could not be read so far
	bool m_full;
	bool m_no_room;				// for a command, a change or a frame behind srm_pure
	bool m_lost_cmd = false;	// for a command: it may explain what comes later
	uint32_t m_unjudged = 0;	// changes behind such a one
	const CPolicy* m_policy;
	char m_other_names[160];

	CVerifyArray<SSwitch> m_switches;
	uint32_t m_number;				// of the last command
	uint32_t m_snap;				// commands of the largest CVARSNAP so far
	uint32_t m_kept;				// the first of them are judged: they switched something
	uint32_t m_asked;				// number of the command that the first m_looked waiting changes wait for, 0: none
	uint32_t m_looked;
	CVerifyArray<uint64_t> m_frames;	// times of the frames behind the first switch, the last ones
	CVerifyArray<SWaiting> m_waiting;
};

}	// namespace

IRule* MakeRuleX08() { return new (std::nothrow) CRuleX08; }

}	// namespace srmd
