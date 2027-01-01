// X2 (F.6): the frame time chain of the engine against QPC. Every FRAME F carries the engine's own values: the
// filtered frame time fTimeDelta, the measured value that went into the filter (the device timer's elapsed time,
// device.cpp:797), dwTimeGlobal and the QPC of the hook. Four relations:
//
//   (a) fTimeDelta[n] = min(0.1, 0.1 x fTimeDelta[n-1] + 0.9 x measured[n]), replayed in float as the engine does it
//       (device.cpp:798-799); fTimeDelta[n-1] is the value in the F of the frame before;
//   (b) measured[n] against the QPC stretch between the two hooks;
//   (c) dwTimeGlobal advances by the QPC stretch while the global timer runs (it counts whole milliseconds, so the
//       check allows one millisecond more);
//   (d) the RTA of a TIMER event equals the QPC stretch since the run's zero. RTA is credited at timer frames, so it
//       may lag the event by the time since the last one, never more and never run ahead. The last one is the last F;
//       but a start, a split and a finish can lie inside a timer frame, before it credits its own stretch (the
//       automatic start, the split of a level change, the last split): there it is the F before, with a load between.
//       An event whose last timer frame is not in the take can only be seen to run ahead.
//
// And in every frame that the engine measured itself, also in those that are exempt below: it never gives more than 0.1 s of fTimeDelta
// (device.cpp, the same line as (a)), never less than 0, and 0 while the game is paused. Another value, or one that is no number, is a finding.
// Only the constant step and the driven branch write values of their own. The constant step is a finding by itself: only a debug build has a
// command for it.
//
// "The frame before" is the last F, also across the border of two blocks. The ANCHOR in front of a block says the same once more, because a
// reader may begin there; the recorder writes the values of the last F into it. One that says something else is a finding, and nothing is
// counted from it.
//
// The QPC of a frame against the time of its record: the recorder's thread moves its time on by the QPC of every fact and by its own look at
// QPC. So a record is never earlier than the QPC in it (x2_record_ms), and it is later only by the time for which the fact waited. The game's
// thread can lose the processor before it hands the fact over, so later ones are a finding from x2_window_frames in a window on. The time of a
// record lies between the seal before its group and that of its group: X1 compares those with the clocks of the recorder's own thread.
//
// The tolerance of (a) is that of float rounding: record and rule count with the same numbers. For (b) and (c) it is x2_frame_us +
// x2_frame_rel of the value. A finding: at least x2_window_frames frames and more than x2_window_share of the checked frames of a window
// of x2_window_s fail (a), (b) or (c); the game's time or dwTimeGlobal wins or loses more than x2_lead_ms on QPC within a window; the mean of
// the game's time or of dwTimeGlobal over QPC time is off 1 by more than x2_mean_ratio; a frame time is no number; or (d) is off by more
// than x2_rta_ms. Each mean has x2_lead_ms and x2_pair_us on top, as a window with a late hook has. The mean of the game's time is taken
// twice, as it is and with x2_pair_us at most for what one frame is off: otherwise a single large value could make up for a clock that is
// wrong all the time.
//
// The hook reads QPC a little after the engine's timers. When Windows takes the processor away between the readings, that frame
// measures less than QPC says and a later one as much more. On a full PC the hook is late in several frames in a row, each time by
// another time, and only the frames together fit. So a frame that fails (b) or (c), but not (a), begins a stretch: from it on both timers
// and QPC are summed over the checked frames that follow one another. As soon as the sums agree within the tolerance of one frame, nothing
// in the stretch counts. When they do not within kStretch frames, in front of a frame that is off by more than x2_pair_us or of one that is not
// checked, the first frame counts, and the next one that fails begins a stretch of its own. So a step that nothing makes up for (Windows can take
// the processor away while the engine reads its timer and starts it anew) counts once. A device timer that runs at another speed is off in
// the same direction in every frame: its sums never agree again, and every frame counts.
//
// That does not hold for dwTimeGlobal. Its whole milliseconds hide a wrong speed in most frames, and the rounding of the next ones brings the
// sums back. A late hook puts both timers off by the same time, so a frame in which the two disagree with each other is never part of a
// stretch. What the rounding still hides adds up over a window.
//
// The game's time is what physics and the actor get: fTimeDelta, and neither the measured value nor the device timer. The relations (a) and
// (b) alone do not bound it, because a few frames of a window may fail them by any amount. A frame wins what its fTimeDelta is above the one
// that the filter gives for the QPC stretch, divided by 0.9: the filter hands a tenth of it on to the next frame. For a right filter below
// the 0.1 s that is the measured value without QPC. A measured value that never reaches fTimeDelta (another fTimeDelta was written, or the
// 0.1 s cut it off while QPC stayed below them) pays for nothing. One case is honest: the frame behind a late hook measures what the hook took,
// and the 0.1 s cut that off. There it counts as far as the frames in front of it, one behind the other, lost time.
//
// This time is summed over each window too: a clock that is fast within the tolerance of a frame during a run, and slow in front of it
// or behind it, is right over the take. For the same reason a window is not only judged by what is left at its end, but by the largest
// way between two points in it: a run can begin and end anywhere. A point that the very next frame takes back does not count there, however
// far it is: that is a late hook. A late hook in the last frame of a window puts both windows off, and nothing gives back what a late
// hook in front of a pause or of the end takes, or a step of the engine's timer. So a window has as much on top as its worst frame is off,
// x2_pair_us at most. That holds from x2_listed_ms on: smaller frames have room in x2_lead_ms, and such a frame is always listed.
//
// Frames that are off without being a finding are not among those that agree in the line of the pass, and when they put a clock off by
// x2_listed_ms or more within a second, a line of its own says how many they are and where it was the most.
//
// Exempt: paused, constant-fps, lockstep (driven branch) and driven-timer frames, precache frames, frames without a
// ready level (loading, main menu without a level), an F that stands for several frames, and every frame whose frame before
// was exempt or is not known: after a pause the device timer still holds its paused stretch, so (b) and (c) do not hold for
// the first frame behind it although the game is honest.
//
// Both clocks are bounded in them too, but for the driven ones (X17 tells those). The game's time never gets more than the filter gives for the time
// that the timers ran, and dwTimeGlobal never more than that time, but for what the frames in front of it lost, one behind the other (of the game's
// time 0.1 s at most). What the clocks win over that is summed up over a window (x2_left_ms) and over the take (x2_left_take_ms), and so is what they
// lose and no frame behind gives back, in a level. No debt of a clock is longer than one frame can win: the rest of it is lost at once, but for what the
// last frame lost of dwTimeGlobal, which the next one can give back whole. When a
// compared frame lost what a frame that is left out wins back, the sums over the compared frames get it back too, so that nobody wins it a second
// time. Takes with right clocks win 2 ms so and lose 1 ms at most.
//   - How long the timers ran in a frame at a pause: QPC up to the PAUSE record and from the next one on. When records and flags do not fit together,
//     it is what dwTimeGlobal got, up to QPC: then the two clocks are compared with each other.
//   - The game's time gets nothing in a paused frame. The device timer holds what it ran until the first frame behind the pause, which gets all of it.
//   - The whole milliseconds of dwTimeGlobal do not add up: over a run of such frames, one behind the other, they are 1 ms at most, and that is
//     forgiven once for the run. A pause of any number of frames is one run. The compared frame behind the run gets that rest into its sums: with a
//     right clock the rounding of the compared frames takes it back, and with another one many short runs add up there.
//   - The recorder takes the time of a PAUSE record before the timers stop or go on. When Windows takes the processor away between the two, both clocks
//     run on for that time, or stand. One such frame in a window, from half of x2_left_ms on, may be off by x2_pair_us at most, if both clocks are; from
//     x2_listed_ms on it is listed.
//   - The game's time of the frames whose numbers are missing is unknown. That of the F behind them is bounded by QPC, but not from below. So in a level
//     no numbers may be missing for less than kLoadSeconds, and the places are listed: how many, how long in all, and the most within a window. What the
//     frames in front of them lost is lost, but for the last one of those: its hook can have been late, x2_pair_us at most. That is listed and added up.
//     dwTimeGlobal goes on with QPC there too, also through the load of a level.
//     Only the load clock of the script player moves it (TASLoadClock.h): to the next multiple of kLoadClockMs, where it stands until the first
//     frame behind the load. So it wins there, or it loses when the load goes on for longer than the way to the multiple was. Such a step needs the bit
//     of the script player in the take. A loss of kHeldSeconds at most is told as any other loss without the bit. X5 looks at the physics steps behind
//     missing numbers.
//   - The hook can be late in the first F behind missing numbers or behind a pause. Nothing can be compared there, but dwTimeGlobal shows how much it
//     lacks. The frame behind it may win that once, x2_pair_us at most, when dwTimeGlobal wins it too; from x2_listed_ms on it is listed.
//     Where the load clock stands on its multiple, it shows nothing, and the frame behind it may win x2_pair_us.
//   - What the points about records and late hooks forgive is added up over the take. Above x2_left_take_ms it is a finding.
//
// What makes a frame exempt needs a record of its own, or it is a finding. When the group or the one before it counts lost records or has a block that
// cannot be read, nobody knows; the state of the timers is that of the next F then.
//   - paused: the last PAUSE of the timers, or STATE, says so. A frame that is not paused while they say so is a finding too, and from it on the game runs;
//   - in the precache: a load or a new picture mode (LOADSTEP, KERNEL, QUICKLOAD, LOADTITLE, LEVEL, SAVE_LOAD, VIDMODE) since the last F, and at most
//     kPrecache frames behind it that are not paused. The engine counts them down from 30, 20 or 50, and stands still only without the focus, in a pause;
//   - without a level: a KERNEL record (start or disconnect) since the last F when the level goes away, because a quickload keeps it, and a LOADSTEP
//     when one is ready again. There are no physics steps between two F without a level, and kReadyUs behind the last LOADSTEP the level is
//     ready, or a KERNEL record says why not, or the main menu is there: a start that failed leads to it.
//
// An F stands for several frames in two cases only: without a level, where the recorder writes one in 16.7 ms, and in the first frame behind a
// load, which has the flag "precache". There the numbers that are missing are those of the loading screen: one for each LOADSTEP and at most kLoadScreen more (measured: 21). Else
// the recorder writes every frame of a level or counts what it lost. A number that is missing without such a load or count is a finding, and so is one
// between two F with a level that are less than kLoadSeconds apart. Measured: 1.2 s at least in 186 quickloads, 3.6 s in 84 changes of a level.
//
// The timers can also stand and go on again between two F (a box that is answered at once): no F has the flag "paused"
// then, and the timers lack the time of the pause in this one frame. The EVT PAUSE records say how long it was. That time is
// added to both timers, and the frame is checked as any other. A record that repeats the state before it changes nothing (pauseMngr::Pause). Only
// beside lost records it may be the second one of a pause whose length nobody knows: such a frame is exempt, but the next one is not.
//
// A pause stops every clock rightly, however short it is and however many there are. The report says how many there were, and how many frames were
// left out and why; it judges neither. The text report has no line of the pass. So when more than a tenth of the frames with a level are left out and no
// pause, no load and no script player is the reason, a listed line says how many of each kind. A load is the reason for kPrecache frames behind it, when
// no level was there before it or when it took kLoadSeconds.

#include "SrmRule.h"

namespace srmd {

namespace {

enum { kMaxTimers = 1u << 20, kMaxEvents = 1u << 20, kMaxLines = 4, kStretch = 16, kSameTime = 16 };
enum { kPrecache = 60, kLoadScreen = 64 };		// frames of a precache; numbers behind a load that no LOADSTEP stands for
const uint32_t kLoadClockMs = 1u << 17;			// c_tas_load_clock_period_ms (TASLockstepMath.h)
const uint64_t kScriptPlayer = 1;				// SRMD_FEATURE_REPLAYER (SRMDemoFacts.h)
const double kLoadSeconds = 0.3;				// no load in a level is shorter
const double kHeldSeconds = 0.1;				// what the load clock holds back at least to be told as that clock: above every late hook
const uint64_t kReadyUs = 30000000;		// measured: 0.16 s at most in 886 loads, and 5.9 s in a take that ends there

enum EEventAt : uint8_t { AT_PAUSE, AT_RUN, AT_STATE_PAUSED, AT_STATE_RUNS, AT_LOAD, AT_KERNEL, AT_PICTURE };	// AT_KERNEL: a load too; AT_PICTURE: another picture mode
struct SEventAt { uint64_t t_us; EEventAt kind; };
// What the records say about the time between two F. stood: how long the timers stood in pauses that began and ended there. still: the same with
// the pauses that began before it or go on behind it. paused: the state at its end. whole: both times are known. changes: a pause begins or ends.
// kernel_us: the last KERNEL record, 0 without one.
struct SBetween { double stood, still; bool paused, whole, changes, load, picture; uint64_t kernel_us; };
// A clock without QPC over a window, in seconds. high, low: how far it went from the beginning of the window, without points that the next
// frame takes back; worst: the most that one frame is off.
struct SLead
{
	double sum, high, low, worst;
	void Add(double by)
	{
		const double next = sum + by, less = by < 0 ? next : sum, more = by < 0 ? sum : next;
		if (less > high) high = less;
		if (more < low) low = more;
		if (RuleAbs(by) > worst) worst = RuleAbs(by);
		sum = next;
	}
	// The largest way, below zero when the clock was more behind than ahead.
	double Most() const
	{
		const double way = high - low;
		return RuleAbs(sum) >= way ? sum : high >= -low ? way : -way;
	}
};
struct SWindow { uint64_t number; uint32_t checked, failed; SLead game, global; };
// Something that is wrong in some frames: how many, and the first one.
struct SCount
{
	uint32_t frames;
	uint64_t at;
	void Add(uint64_t t) { if (!frames++) at = t; }
};
// The same for something that a few frames of a window may be.
struct SOften { uint64_t window; uint32_t in_window; SCount bad; };
// The windows in which a clock is too far off: how many, and the first one.
struct SBadLead { uint32_t windows; uint64_t at; double by; };
// How often something happened, and the most of it within a window. at: the times in the last window, from 'first' on; lost: some found no room.
struct SNear
{
	CVerifyArray<uint64_t> at;
	uint32_t count, first, most;
	bool lost;
	SNear() : count(0), first(0), most(0), lost(false) {}
	void Add(uint64_t t, uint64_t window_us)
	{
		++count;
		while (first < at.Count() && t - at[first] >= window_us)
			++first;
		if (first * 2 >= at.Count()) {
			// Only the last window is kept.
			const uint32_t left = at.Count() - first;
			for (uint32_t i = 0; i < left; ++i)
				at[i] = at[first + i];
			at.Truncate(left);
			first = 0;
		}
		if (!at.Push(t, kMaxEvents))
			lost = true;
		const uint32_t within = at.Count() - first;
		if (within > most)
			most = within;
	}
};
// What a clock wins or loses in the frames that are compared with nothing.
struct SOver
{
	uint64_t window;
	double in_window, take;
	SBadLead bad;
	void Add(double by, uint64_t t, uint64_t window_us, double limit)
	{
		if (!(by > 0))
			return;
		if (t / window_us != window || !take) {
			window = t / window_us;
			in_window = 0;
		}
		const bool was = in_window > limit;
		take += by;
		in_window += by;
		if (!was && in_window > limit && !bad.windows++)
			bad.at = window * window_us;
	}
	// The findings of another one too.
	void Add(const SOver& x)
	{
		if (x.bad.windows && (!bad.windows || x.bad.at < bad.at))
			bad.at = x.bad.at;
		bad.windows += x.bad.windows;
		take += x.take;
	}
};
// What the frames up to here lost, in seconds, and nobody gave back yet. A frame that wins time takes from it first what nobody would miss.
// owed: by frames without a level or behind missing ones, by the other ones that are left out, and by compared ones.
const double kMostFrame = 0.1 / 0.9;	// what a frame wins at most, before the filter
enum EOwed { OWED_FREE, OWED_LEFT, OWED_COMPARED, OWED_KINDS };
struct SDebt
{
	double owed[OWED_KINDS];
	uint32_t agree;				// frames that agreed, one behind the other
	double Sum() const { return owed[OWED_FREE] + owed[OWED_LEFT] + owed[OWED_COMPARED]; }
	// Takes so much of it. back: the part that compared frames lost. What is left of 'by'.
	double Take(double by, double& back)
	{
		for (int i = 0; i < OWED_KINDS; ++i) {
			const double part = by < owed[i] ? by : owed[i];
			owed[i] -= part;
			by -= part;
			if (i == OWED_COMPARED)
				back = part;
		}
		return by;
	}
	// No frame gets more than 0.1 s, so nobody gives the rest of a longer debt back. Gives what is lost for good, as Frame. last: what the present
	// frame lost. dwTimeGlobal gives all of that back in the next frame, however much it is, when only the hook was late.
	double Cut(double last = 0)
	{
		const double over = Sum() - (last > kMostFrame ? last : kMostFrame), was = owed[OWED_LEFT];
		double back;
		if (over > 0)
			Take(over, back);
		return was - owed[OWED_LEFT];
	}
	// A frame: how much it won or lost, whether it is right by itself. Gives what is lost for good in frames that are left out.
	// A hook that is as late in the next frame too agrees there and gives back only later, so not the first frame that agrees ends a debt, but
	// kStretch of them. A paused frame counts neither way: the timer holds what it has until the pause ends.
	double Frame(double by, bool agrees, bool paused, EOwed kind, double& won, double& back)
	{
		won = back = 0;
		if (by > 0)
			won = Take(by, back);
		else
			owed[kind] -= by;
		if (paused)
			return 0;
		agree = agrees ? agree + 1 : 0;
		if (agree < kStretch)
			return 0;
		const double lost = owed[OWED_LEFT];
		owed[OWED_FREE] = owed[OWED_LEFT] = owed[OWED_COMPARED] = 0;
		return lost;
	}
};
// A checked frame of a stretch. off: the timer without QPC, in seconds; before: a frame of the window before.
struct SWaiting { double off_timer, off_global, qpc; bool fits, before; };
struct STimerCheck { uint64_t t_us; uint64_t rta_ticks, zero_qpc; uint8_t kind; };

// Why a frame is compared with nothing. Others: those behind one of these, behind missing numbers or a lost record, and those with the constant step.
enum ELeft { LEFT_PAUSED, LEFT_NO_LEVEL, LEFT_PRECACHE, LEFT_DRIVEN, LEFT_OTHER, LEFT_KINDS };
const char* const kLeft[LEFT_KINDS] = { "paused", "without a level", "in the precache", "driven by a script", "others" };

// What needs a record beside it, and what is told when there is none. In the order of the lines of the report.
enum ENoRecord { NO_NUMBER, NO_PAUSE, NO_RUN, NO_LOAD, NO_LEVEL, NO_WORLD, NO_READY, NO_RECORDS };
const char* const kNoRecord[NO_RECORDS] = {
	"%u times the number of a frame in a level does not follow on the one before, and no load and no lost record is there for it, first at %s",
	"%u frames are marked as paused while the game runs by its records, first at %s",
	"%u times frames are not marked as paused while the game is paused by its records, first at %s",
	"%u times frames are marked as those of a load, and no record of a load is there for it, first at %s",
	"%u times a level goes away or is ready again, and no record of a load is there for it, first at %s",
	"%u frames without a level have physics steps, first at %s",
	"%u times no level is ready 30 s behind a load, first at %s",
};

const uint32_t kExempt = FRF_PAUSED | FRF_PRECACHE | FRF_TIMERS_DRIVEN | FRF_CONSTANT_FPS | FRF_DRIVEN_BRANCH;

class CRuleX02 : public IRule
{
public:
	CRuleX02()
		: m_ready(false), m_seq(~0u), m_have_base(false), m_base(), m_prev_known(false), m_prev(), m_prev_ok(false), m_prev_driven(false), m_prev_flags(0), m_unread(0),
		m_frames(0), m_checked(0), m_left(), m_sum(), m_sum_bound(), m_sum_global(), m_no_number(), m_outside(), m_paused(), m_constant(), m_anchor(),
		m_ahead(), m_behind(), m_behind_ms(0), m_ahead_ms(0), m_group_times(), m_group_times_ms(0), m_group_frames(false), m_group_first(0), m_group_last(0), m_seal_us(0),
		m_no_record(), m_group_no_record(), m_dropped_before(false), m_gap(false), m_sealed_unread(0), m_debt(), m_debt_global(), m_won(), m_lost(), m_won_global(), m_lost_global(),
		m_steps(0), m_precache(0), m_step_us(0), m_pause_known(true), m_paused_now(false), m_hold(0), m_last_loss(0), m_left_global(0), m_slip_window(~0ull), m_slips(0), m_late(0), m_late_forgiven(false), m_forgiven(0), m_load_clock(), m_stood_global(),
		m_in_pause(false), m_pause_since(0), m_pause_us(0), m_pause_more(0), m_missing_s(0), m_level_frames(0), m_bare(), m_load_left(kPrecache + 1), m_off(0),
		m_run_at(0), m_run_open(false), m_run_game(0), m_run_global(0), m_most(0), m_most_at(0), m_window(), m_before(), m_held(false),
		m_waiting(0), m_last(0), m_bad_windows(0), m_first_bad(0), m_first_bad_share(0), m_bad_game(), m_bad_global(),
		m_last_f(0), m_before_f(0), m_event_next(0), m_same(), m_timer_next(0), m_timer_checked(0), m_timer_bad(0), m_timer_worst(0), m_timer_worst_at(0), m_timer_full(false),
		m_event_full(false), m_frequency(0), m_qpc0(0)
	{
	}

	uint64_t Streams() const override { return (uint64_t(1) << BT_FRAME) | (uint64_t(1) << BT_EVT); }

	void Record(const STakeFacts& f, const SBlockHeader& h, uint64_t t, uint8_t type, const uint8_t* body, size_t n) override
	{
		if (!m_ready)
			Ready(f);
		if (h.type == BT_EVT) {
			SEvtTimer e;
			SEvtPause p;
			SEvtState st;
			// EVT comes before FRAME in a group: the times wait for their frame.
			if (type == EVT_PAUSE && Decode(body, n, p) && p.timer) {
				Event(t, p.on ? AT_PAUSE : AT_RUN);
				Pause(t, p.on);
			}
			if (type == EVT_STATE && Decode(body, n, st)) {
				Event(t, st.flags & STF_PAUSED ? AT_STATE_PAUSED : AT_STATE_RUNS);
				Pause(t, (st.flags & STF_PAUSED) != 0);
			}
			SEvtKernel k;
			if (type == EVT_KERNEL && Decode(body, n, k))
				Event(t, k.kind == KERNEL_QUIT ? AT_LOAD : AT_KERNEL);
			if (type == EVT_GAP)
				m_gap = true;
			if (type == EVT_QUICKLOAD || type == EVT_LOADTITLE || type == EVT_LEVEL || type == EVT_SAVE_LOAD)
				Event(t, AT_LOAD);
			if (type == EVT_VIDMODE)
				Event(t, AT_PICTURE);
			if (type == EVT_TIMER && Decode(body, n, e) && e.tf.zero_qpc) {
				const STimerCheck c = { t, e.tf.rta_ticks, e.tf.zero_qpc, e.kind };
				// RTA stands still after the finish: only a running timer, or the finish itself, says what it is now.
				const bool fresh = (e.tf.state & TFS_RUNNING) || e.kind == TIMER_FINISH;
				if (fresh && !((e.tf.state & TFS_FINISHED) && e.kind != TIMER_FINISH) && !m_timers.Push(c, kMaxTimers))
					m_timer_full = true;
			}
			return;
		}
		if (h.seq != m_seq) {
			m_seq = h.seq;
			m_have_base = false;
		}
		// Behind a block that could not be read nobody knows what the last F was.
		if (f.bad_blocks != m_unread) {
			m_unread = f.bad_blocks;
			m_prev_known = m_pause_known = false;
		}
		if (type == FRAME_ANCHOR) {
			m_have_base = Decode(body, n, m_base);
			if (m_have_base && m_prev_known && (m_base.qpc != m_prev.qpc || m_base.time_global != m_prev.time_global || m_base.frame != m_prev.frame ||
				m_base.ftime_delta != m_prev.ftime_delta || m_base.steps != m_prev.steps))
				m_anchor.Add(t);
			return;
		}
		if (type == FRAME_LOADSTEP) {
			++m_steps;
			m_step_us = t;
		}
		if (type != FRAME_F || !m_have_base)
			return;
		SFrameRec r;
		if (!Decode(body, n, m_base, r)) {
			m_have_base = false;	// the rest of the block has no base
			return;
		}
		Frame(t, r);
		Advance(m_base, r);
		m_prev = m_base;
		m_prev_known = true;
	}

	// The count of lost records is that of the group, or of the one before it when they were lost at its end.
	void Seal(const STakeFacts& f, const SSealPayload& s) override
	{
		const bool lost = s.dropped || f.bad_blocks != m_sealed_unread, unknown = lost || m_dropped_before;
		m_sealed_unread = f.bad_blocks;
		for (int i = 0; i < NO_RECORDS; ++i) {
			SCount& c = m_group_no_record[i];
			if (c.frames && !unknown) {
				if (!m_no_record[i].frames)
					m_no_record[i].at = c.at;
				m_no_record[i].frames += c.frames;
			}
			c.frames = 0;
		}
		if (unknown) {
			m_pause_known = false;
			m_precache = 0;
			m_step_us = 0;
		}
		if (m_group_frames) {
			const uint64_t before = m_group_first < m_seal_us ? m_seal_us - m_group_first : 0, behind = m_group_last > s.t_us ? m_group_last - s.t_us : 0;
			const double ms = double(before > behind ? before : behind) * 0.001;
			if (ms > m_record_ms)
				m_group_times.Add(m_group_first);
			if (ms > m_group_times_ms)
				m_group_times_ms = ms;
		}
		m_group_frames = false;
		m_seal_us = s.t_us;
		m_dropped_before = lost;
		m_gap = false;
	}

	bool Finish(const STakeFacts& f, CRuleOut& out) override
	{
		if (!m_ready)
			Ready(f);
		Timers(~0ull);
		Stretch(true);
		Judge(m_window);
		if (!m_frequency) {
			out.Add("X2", VR_UNKNOWN, 0, "no QPC frequency in the file");
			return true;
		}
		uint32_t findings = 0;
		char a[32], b[32];
		if (m_bad_windows) {
			FormatDemoTime(m_first_bad, true, a, sizeof(a));
			++findings;
			out.Add("X2", VR_FINDING, m_first_bad, "frame times disagree in %u windows of %u s, first at %s (%u of 1000 frames)",
				m_bad_windows, uint32_t(m_window_us / 1000000), a, m_first_bad_share);
		}
		findings += Told(out, "the frame time", m_bad_game);
		findings += Told(out, "dwTimeGlobal", m_bad_global);
		findings += Told(out, "the frame time of %u frames is no number, first at %s", m_no_number);
		findings += Told(out, "the frame time of %u frames is above 0.1 s or below 0, which the engine never gives, first at %s", m_outside);
		findings += Told(out, "the game ran on in %u frames that are marked as paused, first at %s", m_paused);
		findings += Told(out, "%u frames have the constant step of 20 ms, for which only a debug build has a command, first at %s", m_constant);
		findings += Told(out, "%u blocks of frames do not go on from the last frame before them, first at %s", m_anchor);
		for (int i = 0; i < NO_RECORDS; ++i)
			findings += Told(out, kNoRecord[i], m_no_record[i]);
		if (m_ahead.frames) {
			FormatDemoTime(m_ahead.at, true, a, sizeof(a));
			++findings;
			out.Add("X2", VR_FINDING, m_ahead.at, "QPC of %u frames is ahead of the time of their records, by %d ms at most, first at %s", m_ahead.frames, Whole(m_ahead_ms), a);
		}
		if (m_behind.bad.frames) {
			FormatDemoTime(m_behind.bad.at, true, a, sizeof(a));
			++findings;
			out.Add("X2", VR_FINDING, m_behind.bad.at, "QPC of the frames is behind the time of their records in %u windows of %u s, by %d ms at most, first at %s",
				m_behind.bad.frames, uint32_t(m_window_us / 1000000), Whole(m_behind_ms), a);
		}
		if (m_group_times.frames) {
			FormatDemoTime(m_group_times.at, true, a, sizeof(a));
			++findings;
			out.Add("X2", VR_FINDING, m_group_times.at, "the times of the frames of %u groups do not lie between the seals around them, by %d ms at most, first at %s",
				m_group_times.frames, Whole(m_group_times_ms), a);
		}
		findings += Told(out, "the frames that are not compared win", m_won);
		findings += Told(out, "the frames that are not compared lose", m_lost);
		findings += Told(out, "in the frames that are not compared dwTimeGlobal wins", m_won_global);
		SOver lost_global = m_lost_global;
		if (!(f.features & kScriptPlayer))
			lost_global.Add(m_stood_global);
		findings += Told(out, "in the frames that are not compared dwTimeGlobal loses", lost_global);
		if (m_forgiven > m_left_take_s) {
			++findings;
			out.Add("X2", VR_FINDING, 0, "at pauses and loads the clocks are off QPC by %d ms in all, too much for records and hooks that were late", Whole(m_forgiven * 1000));
		}
		if (!(f.features & kScriptPlayer))
			findings += Told(out, "%u times dwTimeGlobal jumps like the load clock of the script player, and the demo does not name that player, first at %s", m_load_clock);
		const SSum& mean = Off(m_sum) ? m_sum : m_sum_bound;
		if (Off(mean)) {
			++findings;
			out.Add("X2", VR_FINDING, 0, "the mean frame time is %d ppm off QPC time over %u frames", Whole(mean.off / mean.qpc * 1e6), mean.frames);
		}
		if (Off(m_sum_global)) {
			++findings;
			out.Add("X2", VR_FINDING, 0, "dwTimeGlobal is %d ppm off QPC time over %u frames", Whole(m_sum_global.off / m_sum_global.qpc * 1e6),
				m_sum_global.frames);
		}
		if (m_timer_bad) {
			FormatSeconds(m_timer_worst, a, sizeof(a));
			FormatDemoTime(m_timer_worst_at, true, b, sizeof(b));
			++findings;
			out.Add("X2", VR_FINDING, m_timer_worst_at, "timer RTA is off QPC by %s s in %u of %u events, worst at %s", a,
				m_timer_bad, m_timer_checked, b);
		}
		if (m_event_full)
			out.Add("X2", VR_UNKNOWN, 0, "too many pauses and loads; the frames behind them were not checked");
		if (RuleAbs(m_most) >= m_listed_s) {
			FormatDemoTime(m_most_at, true, a, sizeof(a));
			out.Add("X2", VR_LISTED, m_most_at, "%u frames are off QPC; within a second a clock was up to %d ms %s, at %s", m_off + m_slips,
				Whole(RuleAbs(m_most) * 1000), m_most > 0 ? "ahead of it" : "behind it", a);
		}
		if (m_pauses.count) {
			const uint64_t open = m_in_pause && m_last_f > m_pause_since ? m_last_f - m_pause_since : 0;
			FormatSeconds(m_pause_us + open + uint64_t(m_pause_more < 1e9 ? m_pause_more * 1e6 : 1e15), a, sizeof(a));
			out.Add("X2", VR_LISTED, 0, "the game was paused %u times, %s s in all, at most %s%u times within %u s", m_pauses.count, a, m_pauses.lost ? "more than " : "", m_pauses.most,
				uint32_t(m_window_us / 1000000));
		}
		if (m_missing.count) {
			FormatSeconds(uint64_t(m_missing_s < 1e9 ? m_missing_s * 1e6 : 1e15), a, sizeof(a));
			out.Add("X2", VR_LISTED, 0, "numbers of frames are missing %u times in a level, %s s in all, at most %s%u times within %u s", m_missing.count, a,
				m_missing.lost ? "more than " : "", m_missing.most, uint32_t(m_window_us / 1000000));
		}
		char why[128];
		uint64_t bare = 0;
		for (uint32_t n : m_bare)
			bare += n;
		if (bare * 10 > m_level_frames) {
			Kinds(m_bare, why);
			out.Add("X2", VR_LISTED, 0, "%u of %u frames in a level are not compared, and no pause, load or script player is the reason: %s", uint32_t(bare), m_level_frames, why);
		}
		if (findings)
			return true;
		if (!m_frames) {
			out.Add("X2", VR_UNKNOWN, 0, "no frame records");
			return true;
		}
		const bool any = Kinds(m_left, why);
		if (!m_checked && !m_timer_checked) {
			out.Add("X2", VR_UNKNOWN, 0, "%u frames, none compared: %s", m_frames, why);
			return true;
		}
		out.Add("X2", VR_PASS, 0, "%u of %u frames and %u timer events agree with QPC%s%s", m_checked - m_off, m_frames, m_timer_checked, any ? "; not compared: " : "", why);
		if (m_timer_full)
			out.Add("X2", VR_UNKNOWN, 0, "more than %u timer events; the rest was not used", m_timers.Count());
		return true;
	}

private:
	// The offsets of a clock from QPC over some frames, in seconds.
	struct SSum
	{
		double off, qpc;
		uint32_t frames;
		void Add(double by, double dq) { off += by; qpc += dq; ++frames; }
	};

	// The kinds of frames that occur, with their numbers. False without any.
	static bool Kinds(const uint32_t (&left)[LEFT_KINDS], char (&text)[128])
	{
		int n = 0;
		text[0] = 0;
		for (int i = 0; i < LEFT_KINDS; ++i)
			if (left[i] && n >= 0 && n < int(sizeof(text)))
				n += snprintf(text + n, sizeof(text) - n, "%s%u %s", n ? ", " : "", left[i], kLeft[i]);
		return n != 0;
	}

	bool Off(const SSum& s) const { return s.qpc > 0 && RuleAbs(s.off) > m_mean_ratio * s.qpc + m_lead_s + m_pair_s; }

	// The finding about the windows in which a clock is too far off; how many findings that makes.
	uint32_t Told(CRuleOut& out, const char* clock, const SBadLead& bad) const
	{
		if (!bad.windows)
			return 0;
		char at[32];
		FormatDemoTime(bad.at, true, at, sizeof(at));
		out.Add("X2", VR_FINDING, bad.at, "%s is off QPC in %u windows of %u s, first at %s by %d ms", clock, bad.windows, uint32_t(m_window_us / 1000000), at,
			Whole(bad.by * 1000));
		return 1;
	}

	uint32_t Told(CRuleOut& out, const char* text, const SCount& c) const
	{
		if (!c.frames)
			return 0;
		char at[32];
		FormatDemoTime(c.at, true, at, sizeof(at));
		out.Add("X2", VR_FINDING, c.at, text, c.frames, at);
		return 1;
	}

	uint32_t Told(CRuleOut& out, const char* text, const SOver& o) const
	{
		if (o.bad.windows) {
			char at[32];
			FormatDemoTime(o.bad.at, true, at, sizeof(at));
			out.Add("X2", VR_FINDING, o.bad.at, "%s %d ms on QPC, above the limit in %u windows of %u s, first at %s", text, Whole(o.take * 1000), o.bad.windows,
				uint32_t(m_window_us / 1000000), at);
		} else if (o.take > m_left_take_s)
			out.Add("X2", VR_FINDING, 0, "%s %d ms on QPC", text, Whole(o.take * 1000));
		else
			return 0;
		return 1;
	}

	static int Whole(double v) { return v > 1e9 ? 1000000000 : v < -1e9 ? -1000000000 : int(v + (v > 0 ? 0.5 : -0.5)); }

	void Ready(const STakeFacts& f)
	{
		m_ready = true;
		if (f.has_clock) {
			m_frequency = f.clock.qpc_frequency;
			m_qpc0 = f.clock.qpc;
		}
		m_tol_us = double(f.policy->LimitMicro("x2_frame_us", 20000000)) * 1e-6;
		m_tol_rel = double(f.policy->LimitMicro("x2_frame_rel", 1000)) * 1e-6;
		m_share_micro = f.policy->LimitMicro("x2_window_share", 10000);
		m_mean_ratio = double(f.policy->LimitMicro("x2_mean_ratio", 2000)) * 1e-6;
		const int64_t least = f.policy->LimitMicro("x2_window_frames", 3000000);
		m_window_frames = least > 0 ? uint32_t(least / 1000000) : 0;
		m_pair_s = double(f.policy->LimitMicro("x2_pair_us", 32000000000)) * 1e-12;
		m_listed_s = double(f.policy->LimitMicro("x2_listed_ms", 10000000)) * 1e-9;
		m_lead_s = double(f.policy->LimitMicro("x2_lead_ms", 20000000)) * 1e-9;
		m_left_s = double(f.policy->LimitMicro("x2_left_ms", 10000000)) * 1e-9;
		m_left_take_s = double(f.policy->LimitMicro("x2_left_take_ms", 100000000)) * 1e-9;
		m_record_ms = double(f.policy->LimitMicro("x2_record_ms", 20000000)) * 1e-6;
		const int64_t rta = f.policy->LimitMicro("x2_rta_ms", 2000000);
		m_rta_us = rta > 0 ? uint64_t(rta / 1000) : 0;
		const int64_t w = f.policy->LimitMicro("x2_window_s", 10000000);
		m_window_us = w > 0 ? uint64_t(w) : 10000000;
	}

	bool Near(double got, double want, double slack_us) const
	{
		const double d = got > want ? got - want : want - got;
		const double big = got > want ? got : want;
		return d <= (m_tol_us + slack_us) * 1e-6 + m_tol_rel * (big < 0 ? -big : big);
	}

	void Frame(uint64_t t, const SFrameRec& r)
	{
		Timers(t);
		++m_frames;
		m_before_f = m_last_f;
		m_last_f = t;
		if (!m_group_frames || t < m_group_first)
			m_group_first = t;
		if (!m_group_frames || t > m_group_last)
			m_group_last = t;
		m_group_frames = true;
		RecordTime(t, r);

		// The frame before is the last F, when that is the frame just before this one.
		const bool prev_known = m_prev_known;
		const uint32_t prev_flags = m_prev_flags, steps = m_steps;
		m_prev_flags = r.flags;
		m_steps = 0;
		const bool next = prev_known && r.frame - m_prev.frame == 1, level = (r.flags & FRF_LEVEL_READY) != 0;
		const bool paused = (r.flags & FRF_PAUSED) != 0;
		const SBetween between = Between(prev_known ? m_prev.qpc : r.qpc, r.qpc, t, prev_known ? (prev_flags & FRF_PAUSED) != 0 : m_pause_known && m_paused_now, paused);
		const double stood = between.stood;	// seconds that the timers stood between the frame before and this one
		const bool exempt_now = (r.flags & kExempt) || !level || (prev_known && !next);
		const bool checkable = m_frequency && !exempt_now && between.whole && !between.paused && next && m_prev_ok;
		const bool own = (r.flags & (FRF_CONSTANT_FPS | FRF_DRIVEN_BRANCH)) != 0;		// the value is not the engine's measured one
		const bool driven = (r.flags & (FRF_DRIVEN_BRANCH | FRF_TIMERS_DRIVEN)) != 0, prev_driven = m_prev_driven;
		m_prev_ok = !exempt_now;
		m_prev_driven = driven;
		const float got = BitsFloat(r.ftime_delta);
		const bool number = BitsFinite(r.ftime_delta) && (!checkable || BitsFinite(r.measured));
		if (!own) {
			if (!number)
				m_no_number.Add(t);
			else if (!(got >= 0 && got <= 0.1f))
				m_outside.Add(t);
			else if (paused && got != 0)
				m_paused.Add(t);
		}
		if (r.flags & FRF_CONSTANT_FPS)
			m_constant.Add(t);
		if (!m_event_full)
			Records(t, r, prev_known, prev_flags, steps, between, driven || prev_driven);
		const bool was = prev_known && (prev_flags & FRF_LEVEL_READY), precache = (r.flags & FRF_PRECACHE) != 0;
		if (level) {
			++m_level_frames;
			if ((steps || between.load) && (!was || (!next && !Short(r))))
				m_load_left = kPrecache + 1;
		}
		if (!checkable) {
			const ELeft why = driven ? LEFT_DRIVEN : own ? LEFT_OTHER : paused ? LEFT_PAUSED : !level ? LEFT_NO_LEVEL : precache ? LEFT_PRECACHE : LEFT_OTHER;
			++m_left[why];
			if (level && !m_load_left && !paused && !(prev_flags & FRF_PAUSED) && !between.changes && !driven && !prev_driven)
				++m_bare[why];
		}
		if (level && !paused && m_load_left)
			m_load_left = precache ? m_load_left - 1 : 0;
		if (!m_frequency)
			return;
		if (!prev_known) {
			Restart(r.flags);
			return;
		}

		const double dq = double(int64_t(r.qpc - m_prev.qpc)) / double(m_frequency);	// seconds
		if (level && was && !next) {
			m_missing.Add(t, m_window_us);
			m_missing_s += dq > 0 ? dq : 0;
		}
		// (a) The engine's filter in float. The frame behind one without a number has none.
		const bool filtered = number && BitsFinite(m_prev.ftime_delta);
		const float prev = filtered ? BitsFloat(m_prev.ftime_delta) : 0;
		const double right = 0.1 * double(prev) + 0.9 * (dq - stood);	// what it gives for the QPC stretch
		if (!checkable) {
			if (own || driven || prev_driven || !filtered) {
				Restart(r.flags);
				return;
			}
			const uint64_t window = t / m_window_us;
			double global = double(int32_t(r.time_global - m_prev.time_global)) * 0.001;
			const bool fit = between.whole && between.paused == paused;
			// With too many pauses for the list nobody knows when the timers ran: only what they win on all of QPC counts.
			double ran = m_event_full ? dq : fit ? (dq > between.still ? dq - between.still : 0) : global < 0 ? 0 : global < dq - 0.001 ? global : dq;
			// A state that STATE changes says nothing about the time of the change, and dwTimeGlobal shows how long it stood.
			if (between.changes && !between.whole && dq - ran - between.still > 0.001)
				m_pause_more += dq - ran - between.still;
			bool clock = false;		// dwTimeGlobal is the load clock here, so it does not show how late the hook was
			if ((steps || between.load || m_event_full) && global - ran > m_left_s) {
				// The load clock of the script player: from any time in this stretch to the next multiple, and on from there. The record of a quickload
				// can have found no room.
				const double jump = double(int32_t(r.time_global - r.time_global % kLoadClockMs - m_prev.time_global)) * 0.001;
				if (jump > ran && jump <= ran + kLoadClockMs * 0.001) {
					clock = true;
					global -= jump - ran;
					m_load_clock.Add(t);
				}
			} else if ((steps || between.load) && ran - global > (fit ? 0.001 : kHeldSeconds) && global >= 0 && r.time_global % kLoadClockMs <= 2) {
				// The multiple was nearer than the end of the load, and the clock stood there. A short time may be a late hook as well: without the script
				// player it is a loss as any other.
				if (ran - global > kHeldSeconds)
					m_load_clock.Add(t);
				else
					m_stood_global.Add(ran - global - 0.001, t, m_window_us, m_left_s);
				clock = true;
				global = ran;
			}
			double slip = global - ran;
			// The hook was late in the frame before.
			if (m_late > 0 && next && (fit || m_event_full) && slip > 0) {
				const double back = slip < m_late + 0.001 ? slip : m_late + 0.001;
				ran += back;
				slip -= back;
				if (!m_late_forgiven) {
					double compared;
					m_debt_global.Take(back, compared);
					Forgive(back, t);
				}
			}
			m_late = 0;
			// The processor was taken away between a PAUSE record and the timers. What the frames before this one lost is given back first.
			const double owed = m_debt_global.Sum(), rest = slip > owed ? slip - owed : slip > 0 ? 0 : slip;
			if (fit && between.changes && m_slip_window != window && RuleAbs(rest) > 0.5 * m_left_s && RuleAbs(rest) <= m_pair_s + 0.001) {
				ran += rest;
				m_slip_window = window;
				Forgive(rest, t);
				if (!paused)
					Late(-rest, true);
			} else if ((fit || m_event_full) && !next && !paused)
				Late(clock ? m_pair_s : -slip, false);
			const EOwed kind = level && was && !m_event_full ? OWED_LEFT : OWED_FREE;
			const double tolerance = m_tol_us * 1e-6 + m_tol_rel * RuleAbs(dq);
			if (!next) {
				// What the game's time got in the frames that are not here is unknown. What the ones before them lost is not. The last of those can
				// have had a late hook, and the frame that made up for it is not here.
				const double lost = m_debt.owed[OWED_LEFT], last = m_last_loss < lost ? m_last_loss : lost, late = last < m_pair_s ? last : m_pair_s;
				m_lost.Add(lost - late, t, m_window_us, m_left_s);
				if (late > 0)
					Forgive(-late, t);
				// The device timer holds no more than what it ran, and the filter had 0.1 s at most in the frame that is not here.
				const double held = m_hold + (fit ? ran : dq) + m_debt.Sum(), most = 0.1 * 0.1 + 0.9 * held;
				if (!paused && !m_event_full)
					m_won.Add((double(got) - (most > 0.1 ? 0.1 : most)) / 0.9 - tolerance, t, m_window_us, m_left_s);
				m_debt = SDebt();
				m_hold = m_last_loss = 0;
				if (paused)
					m_debt.owed[OWED_FREE] = held < kMostFrame ? held : kMostFrame;
			} else if (paused) {
				if (!m_event_full)
					m_hold += ran;
				LeftGame(t, tolerance, true, kind, double(got) / 0.9 - (m_event_full ? ran : 0));
			} else {
				const double most = 0.1 * double(prev) + 0.9 * (m_hold + ran);
				m_hold = 0;
				LeftGame(t, tolerance, false, kind, (double(got) - (most > 0.1 ? 0.1 : most)) / 0.9);
			}
			// Behind a long load the relative part would let a late hook agree, and its loss would be final before the next frame gives it back.
			LeftGlobal(t, next ? tolerance : m_tol_us * 1e-6, paused, kind, global - ran);
			return;
		}
		m_late = m_last_loss = 0;
		const float measured = BitsFloat(r.measured);
		float want = 0.1f * BitsFloat(m_prev.ftime_delta) + 0.9f * measured;
		const bool cut = want > 0.1f;
		if (cut)
			want = 0.1f;
		const bool filter = number && RuleAbs(double(got) - double(want)) <= 1e-6 * RuleAbs(double(want)) + 1e-9;
		// (b) The measured value against QPC. (c) dwTimeGlobal in whole milliseconds against QPC.
		const double timer = double(measured) + stood;
		const double global = double(int32_t(r.time_global - m_prev.time_global)) * 0.001 + stood;
		const bool fits = Near(timer, dq, 0) && Near(global, dq, 1000);

		// What the game got more than the filter gives for the QPC stretch. When the filter cuts that off too, a late hook would not show
		// and what the next frame gives back would: then it is the measured value without QPC. A measured value that was cut off and is
		// above QPC pays for what the frames before this one lost, and for nothing else.
		double game = 0;
		if (filtered) {
			game = (double(got) - (right > 0.1 ? 0.1 : right)) / 0.9;
			const double more = timer - dq;
			if (right > 0.1 && more < 0)
				game = more + (double(got) - double(want)) / 0.9;
			else if (cut && filter && more > 0) {
				const double owed = m_debt.Sum(), back = more < owed ? more : owed;
				if (back > game)
					game = back;
			}
		}
		const double rest = m_left_global;
		m_left_global = 0;
		double won, back;
		m_lost.Add(m_debt.Frame(game, filter && fits, false, OWED_COMPARED, won, back), t, m_window_us, m_left_s);
		m_lost_global.Add(m_debt_global.Frame(Rough(global - dq), filter && fits, false, OWED_COMPARED, won, back), t, m_window_us, m_left_s);

		++m_checked;
		const SWaiting x = { timer - dq, global - dq, dq, fits, false };
		if (number) {
			m_sum.Add(game, dq);
			m_sum_bound.Add(game > m_pair_s ? m_pair_s : game < -m_pair_s ? -m_pair_s : game, dq);
		}
		m_sum_global.Add(x.off_global + rest, dq);
		Run(t, filter && fits, game, x.off_global);
		const uint64_t window = t / m_window_us;
		if (window != m_window.number || !m_window.checked)
			OpenWindow(window);
		++m_window.checked;
		m_window.game.Add(game);
		m_window.global.Add(x.off_global + rest);
		const bool alone = !filter || !Near(global, timer, 1000) || RuleAbs(x.off_timer) > m_pair_s || RuleAbs(x.off_global) > m_pair_s + 0.001;
		if (alone || r.frame - m_last != 1)
			Stretch(true);
		m_last = r.frame;
		if (alone)
			m_window.failed += !filter || !fits;
		else if (!fits || m_waiting)
			Wait(x);
	}

	// QPC of the frame, as take time, against the time of its record.
	void RecordTime(uint64_t t, const SFrameRec& r)
	{
		if (!m_frequency)
			return;
		const double ms = double(int64_t(r.qpc - m_qpc0)) / double(m_frequency) * 1000 - double(t) * 0.001;
		if (ms > m_record_ms) {
			m_ahead.Add(t);
			if (ms > m_ahead_ms)
				m_ahead_ms = ms;
		} else if (ms < -m_record_ms) {
			const uint64_t window = t / m_window_us;
			if (window != m_behind.window || !m_behind.in_window) {
				m_behind.window = window;
				m_behind.in_window = 0;
			}
			if (++m_behind.in_window == (m_window_frames ? m_window_frames : 1))
				m_behind.bad.Add(t);
			if (-ms > m_behind_ms)
				m_behind_ms = -ms;
		}
	}

	// How far a clock of whole milliseconds is off for sure in a frame.
	static double Rough(double by) { return RuleAbs(by) > 0.001 ? by : 0; }

	// Whether the time since the last F is too short for a load in a level.
	bool Short(const SFrameRec& r) const { return m_frequency && double(int64_t(r.qpc - m_prev.qpc)) < kLoadSeconds * double(m_frequency); }

	// Whether the records say why this frame is marked as it is.
	void Records(uint64_t t, const SFrameRec& r, bool prev_known, uint32_t prev_flags, uint32_t steps, const SBetween& between, bool driven)
	{
		const bool level = (r.flags & FRF_LEVEL_READY) != 0, precache = (r.flags & FRF_PRECACHE) != 0, load = steps || between.load, paused = (r.flags & FRF_PAUSED) != 0;
		if (!m_pause_known) {
			m_pause_known = true;
			m_paused_now = paused;
		} else if (paused && !m_paused_now)
			m_group_no_record[NO_PAUSE].Add(t);
		else if (!paused && m_paused_now) {
			m_group_no_record[NO_RUN].Add(t);
			m_paused_now = false;
		}
		if (level || (r.flags & FRF_MENU) || between.kernel_us > m_step_us)
			m_step_us = 0;
		else if (m_step_us && t - m_step_us > kReadyUs) {
			m_group_no_record[NO_READY].Add(t);
			m_step_us = 0;
		}
		if (prev_known) {
			const bool was = (prev_flags & FRF_LEVEL_READY) != 0;
			const uint32_t missing = r.frame - m_prev.frame - 1;
			if (level && missing && !(precache && load && missing <= uint64_t(steps) + kLoadScreen && !(was && Short(r))))
				m_group_no_record[NO_NUMBER].Add(t);
			if (level != was && !(level ? steps != 0 : between.kernel_us != 0))
				m_group_no_record[NO_LEVEL].Add(t);
			if (!level && !was && int32_t(r.steps - m_prev.steps) > 0)
				m_group_no_record[NO_WORLD].Add(t);
			if (precache && !(prev_flags & FRF_PRECACHE) && !load && !between.picture && !driven)
				m_group_no_record[NO_LOAD].Add(t);
		}
		if (!precache || !prev_known || load || between.picture || driven)
			m_precache = 0;
		if (precache && !paused && ++m_precache == kPrecache + 1)
			m_group_no_record[NO_LOAD].Add(t);
	}

	// Nobody knows what the frames before this one lost. In a pause the timer may hold a whole frame for the one behind it.
	void Restart(uint32_t flags)
	{
		m_debt = m_debt_global = SDebt();
		m_hold = m_last_loss = m_left_global = m_late = 0;
		if (flags & FRF_PAUSED)
			m_debt.owed[OWED_FREE] = kMostFrame;
	}

	// What both clocks may be off at a pause or a load.
	void Forgive(double by, uint64_t t)
	{
		m_forgiven += RuleAbs(by);
		if (RuleAbs(by) < m_listed_s)
			return;
		++m_slips;
		if (RuleAbs(by) > RuleAbs(m_most)) {
			m_most = by;
			m_most_at = t;
		}
	}

	// What the frame behind this one may win. forgiven: the loss of this one is in m_forgiven, and not among what the frames owe.
	void Late(double by, bool forgiven)
	{
		m_late = by <= 0.5 * m_left_s ? 0 : by < m_pair_s ? by : m_pair_s;
		m_late_forgiven = forgiven;
	}

	// The pauses of the timers by their records.
	void Pause(uint64_t t, bool on)
	{
		if (on == m_in_pause)
			return;
		m_in_pause = on;
		if (!on) {
			m_pause_us += t > m_pause_since ? t - m_pause_since : 0;
			return;
		}
		m_pause_since = t;
		m_pauses.Add(t, m_window_us);
	}

	// A frame that is compared with nothing: what the game's time wins on QPC.
	void LeftGame(uint64_t t, double tolerance, bool paused, EOwed kind, double by)
	{
		if (!paused)
			m_last_loss = by < 0 ? -by : 0;
		double won, back, lost = m_debt.Cut();
		lost += m_debt.Frame(by, RuleAbs(by) <= tolerance, paused, kind, won, back);
		m_won.Add(won, t, m_window_us, m_left_s);
		m_lost.Add(lost, t, m_window_us, m_left_s);
		// The compared frames that lost it are even now.
		if (back > 0 && m_window.checked) {
			m_window.game.Add(back);
			m_sum.off += back;
			m_sum_bound.off += back < m_pair_s ? back : m_pair_s;
		}
	}

	// The same for dwTimeGlobal.
	void LeftGlobal(uint64_t t, double tolerance, bool paused, EOwed kind, double by)
	{
		// Over a run of frames: what of it is sure follows the sum at a distance of 1 ms, so the rounding to and fro never moves it.
		m_left_global += by;
		const double sure = m_left_global > 0.001 ? m_left_global - 0.001 : m_left_global < -0.001 ? m_left_global + 0.001 : 0;
		m_left_global -= sure;
		double won, back;
		double lost = m_debt_global.Frame(sure, RuleAbs(by) <= tolerance + 0.001, paused, kind, won, back);
		lost += m_debt_global.Cut(-sure);
		m_lost_global.Add(lost, t, m_window_us, m_left_s);
		m_won_global.Add(won, t, m_window_us, m_left_s);
		if (back > 0 && m_window.checked) {
			m_window.global.Add(back);
			m_sum_global.off += back;
		}
	}

	// How far the clocks go off within a second, which begins with a frame that is off.
	void Run(uint64_t t, bool agrees, double game, double global)
	{
		if (m_run_open && t - m_run_at >= 1000000)
			m_run_open = false;
		if (!agrees) {
			++m_off;
			if (!m_run_open) {
				m_run_open = true;
				m_run_at = t;
				m_run_game = m_run_global = 0;
			}
		}
		if (m_run_open) {
			Lead(m_run_game, game, t);
			Lead(m_run_global, global, t);
		}
	}

	void Lead(double& sum, double by, uint64_t t)
	{
		sum += by;
		// By 1 us at least: the rounding of the right frames behind it is not a new place.
		if (RuleAbs(sum) > RuleAbs(m_most) + 1e-6) {
			m_most = sum;
			m_most_at = t;
		}
		// Frames before it can hide a large one in the sum, but a window has more room because of it: it is listed in any case.
		if (RuleAbs(m_most) < m_listed_s && RuleAbs(by) >= m_listed_s) {
			m_most = by;
			m_most_at = t;
		}
	}

	void Event(uint64_t t, EEventAt kind)
	{
		const SEventAt x = { t, kind };
		if (!m_events.Push(x, kMaxEvents))
			m_event_full = true;
	}

	// Records that waited for the recorder's thread at the border of two groups all have the time of the border, and nothing says which of them came
	// before the F. The most of them behind which the state is that of the F; all when there is no such place. Where they end in m_events.
	uint32_t Before(uint64_t until, bool paused, bool then) const
	{
		uint32_t best = paused == then ? m_event_next : ~0u - 1;
		for (uint32_t i = m_event_next; i < m_events.Count() && m_events[i].t_us == until; ++i) {
			if (i - m_event_next == kSameTime)
				return ~0u - 1;
			const EEventAt kind = m_events[i].kind;
			if (kind <= AT_STATE_RUNS)
				paused = kind == AT_PAUSE || kind == AT_STATE_PAUSED;
			if (paused == then)
				best = i + 1;
		}
		return best;
	}

	static void Load(SBetween& b, const SEventAt& x)
	{
		if (x.kind == AT_PICTURE)
			b.picture = true;
		else
			b.load = true;
		if (x.kind == AT_KERNEL)
			b.kernel_us = x.t_us ? x.t_us : 1;
	}

	// What stands between two F. from, to: their QPC, which says more than the times of their records; until: the time of the second record.
	// paused, then: whether the first one is paused, and the second one.
	SBetween Between(uint64_t from, uint64_t to, uint64_t until, bool paused, bool then)
	{
		SBetween b = { 0, 0, paused, true, false, m_same.load, m_same.picture, m_same.kernel_us };
		m_same = SBetween();
		const double per_us = m_frequency ? 1e6 / double(m_frequency) : 0;
		const double begin = double(int64_t(from - m_qpc0)) * per_us, end = double(int64_t(to - m_qpc0)) * per_us;
		double since = begin, sum = 0;
		uint32_t stop = ~0u;
		for (; m_event_next < m_events.Count() && m_events[m_event_next].t_us <= until; ++m_event_next) {
			const SEventAt& x = m_events[m_event_next];
			if (x.t_us == until && stop == ~0u)
				stop = Before(until, b.paused, then);
			if (m_event_next >= stop)
				break;
			if (x.kind == AT_LOAD || x.kind == AT_KERNEL || x.kind == AT_PICTURE) {
				Load(b, x);
				if (x.t_us == until)
					Load(m_same, x);		// it may stand behind this F
				continue;
			}
			const bool on = x.kind == AT_PAUSE || x.kind == AT_STATE_PAUSED;
			m_pause_known = true;
			m_paused_now = on;
			if (on == b.paused) {
				if (x.kind == AT_RUN && (m_gap || m_dropped_before))
					b.whole = false;
				continue;
			}
			if (x.kind == AT_STATE_PAUSED || x.kind == AT_STATE_RUNS)
				b.whole = false;		// when it changed is not known
			const double at = double(x.t_us) < begin ? begin : double(x.t_us) > end ? end : double(x.t_us);
			if (on)
				since = at;
			else
				sum += at - since;
			b.paused = on;
			b.changes = true;
		}
		if (b.paused)
			sum += end - since;
		b.still = sum * 1e-6;
		b.stood = paused || b.paused ? 0 : b.still;
		if (m_event_next == m_events.Count()) {
			m_events.Truncate(0);
			m_event_next = 0;
		}
		b.whole = b.whole && !m_event_full;
		return b;
	}

	// A frame that waits: it fails, or one before it that fails still waits for the frames that make up for it.
	void Wait(const SWaiting& x)
	{
		m_wait[m_waiting++] = x;
		Stretch(false);
	}

	// The first waiting frame always fails. closing: no more frames come that could make up for the waiting ones.
	void Stretch(bool closing)
	{
		while (m_waiting) {
			double timer = 0, global = 0;
			uint32_t done = 0;
			for (uint32_t i = 0; i < m_waiting && !done; ++i) {
				const SWaiting& x = m_wait[i];
				timer += x.off_timer;
				global += x.off_global;
				// The tolerance of one frame, however long the stretch is.
				if (Near(x.qpc + timer, x.qpc, 0) && Near(x.qpc + global, x.qpc, 1000))
					done = i + 1;
			}
			if (!done) {
				if (!closing && m_waiting < kStretch)
					break;
				++(m_wait[0].before ? m_before : m_window).failed;
				done = 1;
			}
			while (done < m_waiting && m_wait[done].fits)
				++done;
			m_waiting -= done;
			memmove(m_wait, m_wait + done, m_waiting * sizeof(m_wait[0]));
		}
		if (m_held && (!m_waiting || !m_wait[0].before)) {
			m_held = false;
			Judge(m_before);
		}
	}

	// The window before is judged when no frame of it waits any more.
	void OpenWindow(uint64_t number)
	{
		if (m_held)
			Stretch(true);
		m_held = m_waiting != 0;
		for (uint32_t i = 0; i < m_waiting; ++i)
			m_wait[i].before = true;
		if (m_held)
			m_before = m_window;
		else
			Judge(m_window);
		m_window = SWindow();
		m_window.number = number;
	}

	void Judge(const SWindow& w)
	{
		if (w.checked && w.failed >= m_window_frames && int64_t(w.failed) * 1000000 > int64_t(w.checked) * m_share_micro) {
			if (!m_bad_windows++) {
				m_first_bad = w.number * m_window_us;
				m_first_bad_share = uint32_t(uint64_t(w.failed) * 1000 / w.checked);
			}
		}
		JudgeLead(w, w.game, m_bad_game);
		JudgeLead(w, w.global, m_bad_global);
	}

	void JudgeLead(const SWindow& w, const SLead& x, SBadLead& bad)
	{
		const double one = x.worst < m_listed_s ? 0 : x.worst < m_pair_s ? x.worst : m_pair_s;
		const double most = x.Most();
		if (RuleAbs(most) > m_lead_s + one && !bad.windows++) {
			bad.at = w.number * m_window_us;
			bad.by = most;
		}
	}

	// (d) for the TIMER events before 'until'; m_frames, m_last_f and m_before_f are those of the F records before them.
	void Timers(uint64_t until)
	{
		while (m_timer_next < m_timers.Count() && m_timers[m_timer_next].t_us < until) {
			const STimerCheck& c = m_timers[m_timer_next++];
			if (!m_frequency)
				continue;
			// The QPC of the event, from its time in the take (E.1), and the stretch since the run's zero in us.
			const uint64_t q = m_qpc0 + c.t_us / 1000000 * m_frequency + (c.t_us % 1000000) * m_frequency / 1000000;
			const int64_t real_us = int64_t(q - c.zero_qpc) / int64_t(m_frequency) * 1000000
				+ int64_t(q - c.zero_qpc) % int64_t(m_frequency) * 1000000 / int64_t(m_frequency);
			const int64_t rta_us = int64_t(c.rta_ticks / m_frequency * 1000000 + c.rta_ticks % m_frequency * 1000000 / m_frequency);
			const int64_t lag = real_us - rta_us;
			const bool in_frame = c.kind == TIMER_START || c.kind == TIMER_SPLIT || c.kind == TIMER_FINISH;
			const uint64_t frame = in_frame ? m_before_f : m_last_f;
			if (m_frames < (in_frame ? 2u : 1u) && lag >= -int64_t(m_rta_us))
				continue;
			++m_timer_checked;
			const int64_t gap = c.t_us >= frame ? int64_t(c.t_us - frame) : 0;
			uint64_t off = 0;
			if (lag < -int64_t(m_rta_us))
				off = uint64_t(-lag);
			else if (lag > gap + int64_t(m_rta_us))
				off = uint64_t(lag - gap);
			if (off) {
				++m_timer_bad;
				if (off > m_timer_worst) {
					m_timer_worst = off;
					m_timer_worst_at = c.t_us;
				}
			}
		}
	}

	bool m_ready;
	uint32_t m_seq;
	bool m_have_base;
	SFrameAnchor m_base;			// what the next F of the block is written against
	bool m_prev_known;
	SFrameAnchor m_prev;			// the last F
	bool m_prev_ok, m_prev_driven;
	uint32_t m_prev_flags;
	uint32_t m_unread;				// blocks that could not be read so far
	uint32_t m_frames, m_checked, m_left[LEFT_KINDS];
	SSum m_sum, m_sum_bound, m_sum_global;	// the game's time, the same with x2_pair_us at most in a frame, dwTimeGlobal
	SCount m_no_number;
	SCount m_outside, m_paused;		// frames whose fTimeDelta the engine never gives, and never in a pause
	SCount m_constant;
	SCount m_anchor;				// blocks
	SCount m_ahead;					// frames whose QPC does not fit the time of their record, and by how much at most
	SOften m_behind;
	double m_behind_ms, m_ahead_ms;
	SCount m_group_times;			// groups whose F do not lie between the seals
	double m_group_times_ms;
	bool m_group_frames;			// the open group has F, and their times
	uint64_t m_group_first, m_group_last, m_seal_us;
	SCount m_no_record[NO_RECORDS], m_group_no_record[NO_RECORDS];	// in the take, and in the open group
	bool m_dropped_before;			// the group before lost records, or a block of it cannot be read
	bool m_gap;						// this one did
	uint32_t m_sealed_unread;		// blocks that could not be read up to the last seal
	SDebt m_debt, m_debt_global;
	SOver m_won, m_lost, m_won_global, m_lost_global;	// of the frames that are compared with nothing
	uint32_t m_steps, m_precache;	// LOADSTEP records since the last F; frames of the precache since the last load
	uint64_t m_step_us;				// the last LOADSTEP while no level is ready behind it, 0: none
	bool m_pause_known, m_paused_now;	// what the records said last about the timers; without any they run, because STATE is in every first group
	double m_hold;					// what the device timer ran in the paused frames up to here, in seconds
	double m_last_loss;				// what the game's time lost in the last frame that was left out and not paused
	double m_left_global;			// what dwTimeGlobal is off since the last frame that was compared, without what is sure and was counted
	uint64_t m_slip_window;			// the last window with a pause whose record is off the timers
	uint32_t m_slips;				// how many
	double m_late;					// what the F before lost because its hook was late, in seconds: the first one behind a load or a pause
	bool m_late_forgiven;
	double m_forgiven;				// what both clocks were off at pauses and loads, in the take
	SCount m_load_clock;			// steps of the load clock of the script player
	SOver m_stood_global;			// what dwTimeGlobal lost where that clock may have stood for a short time
	bool m_in_pause;				// by the records, which are read before the F of their group
	uint64_t m_pause_since, m_pause_us;	// when it began; the time in all that ended
	double m_pause_more;			// how much longer the timers stood in frames where the records do not say when, in seconds
	SNear m_pauses, m_missing;		// the pauses; the places in a level where numbers are missing
	double m_missing_s;				// how long those were, in seconds
	uint32_t m_level_frames, m_bare[LEFT_KINDS];	// frames with a level; those that are left out without a pause, a load or a script player
	uint32_t m_load_left;			// for how many frames from here on a load is the reason
	uint32_t m_off;					// frames that are off by themselves
	uint64_t m_run_at;				// the second that began with one of them
	bool m_run_open;
	double m_run_game, m_run_global;	// what the two clocks are off since then
	double m_most;					// how far a clock went off within such a second, and when
	uint64_t m_most_at;
	SWindow m_window, m_before;		// this one, and the one before it
	bool m_held;					// frames of m_before still wait
	SWaiting m_wait[kStretch];
	uint32_t m_waiting, m_last;		// how many; the number of the last checked frame
	uint32_t m_bad_windows;
	uint64_t m_first_bad;
	uint32_t m_first_bad_share;
	SBadLead m_bad_game, m_bad_global;
	uint64_t m_last_f, m_before_f;		// the times of the last F and of the one before it
	CVerifyArray<SEventAt> m_events;	// the pauses and loads of EVT whose frame has not come yet
	uint32_t m_event_next;
	SBetween m_same;			// the loads and pictures with the time of the last F
	CVerifyArray<STimerCheck> m_timers;
	uint32_t m_timer_next, m_timer_checked, m_timer_bad;
	uint64_t m_timer_worst, m_timer_worst_at;
	bool m_timer_full;
	bool m_event_full;			// a pause or a load found no room, so no later frame is known to be without one
	uint64_t m_frequency, m_qpc0;
	double m_tol_us, m_tol_rel, m_mean_ratio, m_pair_s, m_listed_s, m_lead_s, m_left_s, m_left_take_s, m_record_ms;
	uint32_t m_window_frames;
	int64_t m_share_micro;
	uint64_t m_rta_us, m_window_us;
};

}	// namespace

IRule* MakeRuleX02() { return new (std::nothrow) CRuleX02; }

}	// namespace srmd
