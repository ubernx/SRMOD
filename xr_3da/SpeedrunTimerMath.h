#ifndef SPEEDRUN_TIMER_MATH_H
#define SPEEDRUN_TIMER_MATH_H
#pragma once

// Pure accounting of the speedrun timer (SpeedrunTimer.cpp). No engine includes: also compiled by
// tests/srm_timer_math_test.cpp.
#include <stdint.h>
#include <float.h>
#include <math.h>

#if !defined(_M_IX86)
// _controlfp's precision mask (_MCW_PC, used by SSrmPrecise) exists on 32-bit x86 only.
#error SpeedrunTimerMath.h: SSrmPrecise needs 32-bit x86 (_MCW_PC)
#endif

// One clock (RTA or IGT). Real time and lockstep ticks are kept apart: a stretch of ticks is
// exact (whole milliseconds), and play outside lockstep adds exactly what it added before
// (tick_ms is 0 there, and x + 0.0 is x). Only IGT holds ticks; RTA is the raw wall clock and its
// tick_ms stays 0.
struct SSrmClock
{
	double		wall_seconds;
	uint64_t	tick_ms;
	SSrmClock() : wall_seconds(0.0), tick_ms(0) {}
	void	reset()			{ wall_seconds = 0.0; tick_ms = 0; }
	double	seconds() const	{ return wall_seconds + double(tick_ms) / 1000.0; }
};

// The stretch between two consecutive timer frames. "Earlier frame" is the first of the two.
struct SSrmStretch
{
	double		wall_seconds;	// QueryPerformanceCounter difference
	uint32_t	prev_tick_ms;	// the tick length when the earlier frame advanced a lockstep tick, else 0
	bool		prev_lockstep;	// the earlier frame ran in lockstep (with or without a tick)
	bool		load_gap;		// a loading title was shown inside the stretch
};

// igt_open: the gate decision of the frame that ends the stretch (as today).
// RTA is the raw wall clock in every mode: every stretch (load gap, lockstep tick, play) adds its QPC wall
// time, so a hitch shows in RTA as it happened.
inline void srm_credit(SSrmClock& rta, SSrmClock& igt, const SSrmStretch& s, bool igt_open)
{
	rta.wall_seconds += s.wall_seconds;		// real time in every case: loads, ticks, play, pauses
	if (s.load_gap)							// a load: never in-game time
		return;
	if (s.prev_tick_ms) {					// exactly one lockstep tick: IGT counts the tick, not the wall time
		if (igt_open) igt.tick_ms += s.prev_tick_ms;
		return;
	}
	if (igt_open && !s.prev_lockstep)		// a lockstep frame without a tick has no game time
		igt.wall_seconds += s.wall_seconds;
}

// For the srm demo recorder only (SSrmTimerFacts::zero_qpc): the QPC at which the RTA of a run that a timer frame
// starts is 0. The run begins inside that frame and srm_credit then adds the frame's whole stretch (the load), so the
// zero lies at the start of the stretch, the last timer frame or reset. Without a previous sample the stretch is 0.
inline uint64_t srm_run_zero_qpc(uint64_t prev_timer_qpc, uint64_t now_qpc, uint64_t qpc_freq)
{
	return (prev_timer_qpc && qpc_freq) ? prev_timer_qpc : now_qpc;
}

// The engine runs the x87 FPU at 24-bit precision (FPU::m24r) and compiles with /arch:SSE, so double
// arithmetic is done by the x87 and every result is rounded to a float. tick_ms / 1000.0 is then not the
// nearest double to the tick time, and the timer's truncating display shows one unit too few on some
// ticks (8030 ms as 0:08.029). This scope sets 53-bit precision and restores the previous precision when
// it ends. With on == false it does nothing.
struct SSrmPrecise
{
	explicit SSrmPrecise(bool on = true) : m_on(on), m_saved(0)
	{
		if (!m_on)
			return;
		m_saved = _controlfp(0, 0) & _MCW_PC;
		_controlfp(_PC_53, _MCW_PC);
	}
	~SSrmPrecise()
	{
		if (m_on)
			_controlfp(m_saved, _MCW_PC);
	}
private:
	SSrmPrecise(const SSrmPrecise&);
	SSrmPrecise& operator=(const SSrmPrecise&);
	bool			m_on;
	unsigned int	m_saved;
};

// The seconds of a clock. A clock without ticks returns its wall time untouched (no arithmetic, so play
// outside lockstep reads exactly what it read before); a clock with ticks is summed at 53 bits.
inline double srm_seconds(const SSrmClock& c)
{
	if (c.tick_ms == 0)
		return c.wall_seconds;
	volatile double result;
	{
		SSrmPrecise precise;
		// The operands are read through volatiles after the precision is set, so the optimizer cannot
		// compute the sum before the _controlfp call. The expression is the one of SSrmClock::seconds().
		volatile double wall = c.wall_seconds;
		volatile uint64_t tick_ms = c.tick_ms;
		result = wall + double(tick_ms) / 1000.0;
	}
	return result;
}

// Display only: the RTA wall time since the last timer frame that the next timer frame will credit to RTA.
// Render adds it to RTA so the panel keeps moving on loading screens, where no timer frame runs. 0 when the
// run is not counting (not running, suspended or finished), or without a valid previous QPC sample. Every
// stretch credits its wall time to RTA (srm_credit), ticks included, so there is no other exception.
inline double srm_live_rta_seconds(bool counting, uint64_t last_qpc, uint64_t now_qpc, uint64_t qpc_freq)
{
	if (!counting || !last_qpc || !qpc_freq || now_qpc <= last_qpc)
		return 0.0;
	return double(now_qpc - last_qpc) / double(qpc_freq);
}

// Whether the panel treats the timer as counting: a running run, or an armed auto-start inside a load title whose first timer frame starts the run (that frame credits the load to the new run, so the panel shows it live). Never while suspended or after the final split.
inline bool srm_panel_counting(bool running, bool auto_start_armed, bool load_title_pending, bool suspended, bool finished)
{
	return (running || (auto_start_armed && load_title_pending)) && !suspended && !finished;
}

// A timer row uses its idle colour only while its timer is not running and its value is still 0.
inline bool srm_row_idle(bool running, double value_seconds)
{
	return !running && !(value_seconds > 0.0);
}

// a - b, at 53 bits when precise is true (a difference of two tick times, such as Map or a split row).
inline double srm_difference(double a, double b, bool precise)
{
	volatile double result;
	{
		SSrmPrecise scope(precise);
		volatile double va = a;		// read after the precision is set (see srm_seconds)
		volatile double vb = b;
		result = va - vb;
	}
	return result;
}

// ---------------------------------------------------------------------------------------------------------
// Hand hard reload: a hard reload by hand (a quicksave made before the actor's first update, then a quickload
// of it) costs no IGT, as quickhardload costs none. The engine calls the srm_hr_* functions from its hooks
// (the plan). Terms:
//   reset point  the level's objects are (re)created: the first scheduler point after a new level was
//                constructed (F1), or Game:QuickLoad.
//   window W     from a reset point to the first scheduler pass that runs unpaused with an actor.
//   dead save    a save written while W is open and the actor exists.
//   span         reset point -> quick load of the dead save. igt_base is the IGT at the reset point.
// A confirm assigns igt = igt_base (assignment: x + a - a is not x with the engine's 24-bit x87 doubles).
// ---------------------------------------------------------------------------------------------------------

enum { SRM_HAND_RELOAD_LIVE_MS = 1000 };	// P1: the quick load must follow the close of W by at most this much game clock

enum ESrmHrEventCode
{
	SRM_HR_NONE = 0,	// nothing to log
	SRM_HR_OPEN,		// a window opened (scheduler point after a new level; a quick load that found nothing else to report)
	SRM_HR_DEAD_SAVE,	// a save was written in W with the actor present
	SRM_HR_CLOSE,		// W closed (with a dead save: the span lives on; without: the span is dropped)
	SRM_HR_EXPIRE,		// the span ran out of the live bound at a scheduler point
	SRM_HR_CANCEL,		// the span was dropped
	SRM_HR_CONFIRM,		// a quick load of the dead save: igt was assigned igt_base
	SRM_HR_SKIP,		// a quick load of the dead save that applies nothing
};

enum ESrmHrWhy
{
	SRM_HR_WHY_NONE = 0,
	SRM_HR_WHY_LEVEL_NEW,			// open: after a new level. cancel: a new level was constructed
	SRM_HR_WHY_QUICK_LOAD,			// open: a quick load is a reset point
	SRM_HR_WHY_DEAD_SAVE,			// close: W closed with a dead save
	SRM_HR_WHY_NO_DEAD_SAVE,		// close: W closed without a dead save
	SRM_HR_WHY_LIVE_TIMEOUT,		// expire, cancel: more than SRM_HAND_RELOAD_LIVE_MS after the close
	SRM_HR_WHY_SAVE_AFTER_CLOSE,	// cancel: a later save of the same name
	SRM_HR_WHY_OTHER_LOAD,			// cancel: a quick load of another save
	SRM_HR_WHY_EXPLICIT,			// cancel: srm_hr_cancel (split, skip, undo, final split, quickhardload's save)
	SRM_HR_WHY_SUSPENDED,			// cancel, skip: the timer is suspended (editor)
	SRM_HR_WHY_NO_RUN,				// skip: no run is going
	SRM_HR_WHY_FINISHED,			// skip: the run is finished
	SRM_HR_WHY_CANCELLED,			// skip: the span had been cancelled or had expired before this load
};

struct SSrmHrEvent
{
	int		code;		// ESrmHrEventCode
	int		why;		// ESrmHrWhy
	bool	opened;		// a window was opened by this call (scheduler point: the opening of F1, also when W closed in the same
						// call, then code is the close; quick load: the new window of the load, unless suspended)
	SSrmHrEvent() : code(SRM_HR_NONE), why(SRM_HR_WHY_NONE), opened(false) {}
	SSrmHrEvent(int c, int w, bool o = false) : code(c), why(w), opened(o) {}
};

struct SSrmHandReload
{
	bool		new_level;		// a level was constructed; its F1 has not come yet
	bool		span;			// igt_base is valid (a reset point has passed and the span lives)
	bool		window_open;	// W is open
	bool		dead_save;		// a dead save was written in this span; save_name names it
	bool		dead_kept;		// the span ended without a confirm; save_name still names the dead file (for skip(cancelled))
	char		save_name[260];	// lower case, without ".sav"
	uint32_t	close_ms;		// the game clock at the pass that closed W
	SSrmClock	igt_base;
	SSrmHandReload() : new_level(false), span(false), window_open(false), dead_save(false), dead_kept(false), close_ms(0)
	{
		save_name[0] = 0;
	}
};

// The raw IGT: what IGT would be without any hand reload. Call it with the stretch srm_credit gets.
inline void srm_credit_raw(SSrmClock& igt_raw, const SSrmStretch& s, bool igt_open)
{
	SSrmClock scratch_rta;
	srm_credit(scratch_rta, igt_raw, s, igt_open);
}

// A save name as the timer compares it: lower case (ASCII), without a trailing ".sav", at most 259 characters.
inline void srm_hr_normalise(char (&out)[260], const char* name)
{
	int n = 0;
	if (name) {
		for (; name[n] && n < 259; ++n) {
			char c = name[n];
			if (c >= 'A' && c <= 'Z')
				c = char(c - 'A' + 'a');
			out[n] = c;
		}
	}
	out[n] = 0;
	if (n >= 4 && out[n - 4] == '.' && out[n - 3] == 's' && out[n - 2] == 'a' && out[n - 1] == 'v')
		out[n - 4] = 0;
}

inline bool srm_hr_same_name(const char* a, const char* b)
{
	for (;; ++a, ++b) {
		if (*a != *b)
			return false;
		if (!*a)
			return true;
	}
}

inline const char* srm_hr_event_name(int code)
{
	switch (code) {
	case SRM_HR_OPEN:		return "open";
	case SRM_HR_DEAD_SAVE:	return "dead_save";
	case SRM_HR_CLOSE:		return "close";
	case SRM_HR_EXPIRE:		return "expire";
	case SRM_HR_CANCEL:		return "cancel";
	case SRM_HR_CONFIRM:	return "confirm";
	case SRM_HR_SKIP:		return "skip";
	default:				return "none";
	}
}

inline const char* srm_hr_why_name(int why)
{
	switch (why) {
	case SRM_HR_WHY_LEVEL_NEW:			return "level_new";
	case SRM_HR_WHY_QUICK_LOAD:			return "quick_load";
	case SRM_HR_WHY_DEAD_SAVE:			return "dead_save";
	case SRM_HR_WHY_NO_DEAD_SAVE:		return "no_dead_save";
	case SRM_HR_WHY_LIVE_TIMEOUT:		return "live_timeout";
	case SRM_HR_WHY_SAVE_AFTER_CLOSE:	return "save_after_close";
	case SRM_HR_WHY_OTHER_LOAD:			return "other_load";
	case SRM_HR_WHY_EXPLICIT:			return "explicit";
	case SRM_HR_WHY_SUSPENDED:			return "suspended";
	case SRM_HR_WHY_NO_RUN:				return "no_run";
	case SRM_HR_WHY_FINISHED:			return "finished";
	case SRM_HR_WHY_CANCELLED:			return "cancelled";
	default:							return "";
	}
}

// Ends the span. The dead file's name is kept (dead_kept) so that a reload of it can be reported as skipped.
inline void srm_hr_end_span(SSrmHandReload& h)
{
	h.dead_kept = h.dead_save;
	h.span = false;
	h.window_open = false;
	h.dead_save = false;
}

// A new window with base = igt (a reset point).
inline void srm_hr_open_window(SSrmHandReload& h, const SSrmClock& igt)
{
	h.span = true;
	h.window_open = true;
	h.dead_save = false;
	h.dead_kept = false;
	h.save_name[0] = 0;
	h.igt_base = igt;
}

// The constructor of a new IGame_Level. The window opens at the next scheduler point (F1).
inline SSrmHrEvent srm_hr_level_new(SSrmHandReload& h)
{
	SSrmHrEvent ev;
	if (h.span) {
		srm_hr_end_span(h);
		ev = SSrmHrEvent(SRM_HR_CANCEL, SRM_HR_WHY_LEVEL_NEW);
	}
	h.dead_kept = false;			// the dead file belongs to the previous level
	h.new_level = true;
	return ev;
}

// Every Engine.Sheduler.Update() point, before the pass. A disabled timer (editor) drops everything.
inline SSrmHrEvent srm_hr_scheduler_point(SSrmHandReload& h, const SSrmClock& igt, bool enabled, bool paused,
	bool actor_present, uint32_t game_ms)
{
	SSrmHrEvent ev;
	if (!enabled) {
		if (h.span)
			ev = SSrmHrEvent(SRM_HR_CANCEL, SRM_HR_WHY_SUSPENDED);
		srm_hr_end_span(h);
		h.new_level = false;
		return ev;
	}
	if (h.new_level) {
		h.new_level = false;
		srm_hr_open_window(h, igt);
		ev = SSrmHrEvent(SRM_HR_OPEN, SRM_HR_WHY_LEVEL_NEW, true);
	}
	if (h.window_open && !paused && actor_present) {
		h.window_open = false;
		if (h.dead_save) {
			h.close_ms = game_ms;
			ev.code = SRM_HR_CLOSE;
			ev.why = SRM_HR_WHY_DEAD_SAVE;
		} else {
			h.span = false;
			ev.code = SRM_HR_CLOSE;
			ev.why = SRM_HR_WHY_NO_DEAD_SAVE;
		}
		return ev;
	}
	if (h.span && !h.window_open && h.dead_save && uint32_t(game_ms - h.close_ms) > uint32_t(SRM_HAND_RELOAD_LIVE_MS)) {
		srm_hr_end_span(h);
		ev = SSrmHrEvent(SRM_HR_EXPIRE, SRM_HR_WHY_LIVE_TIMEOUT);
	}
	return ev;
}

// After a save file was written (CALifeStorageManager::save). In W with the actor: the dead save (the latest wins).
// After W: a save of the same name overwrites the dead file with a live state and cancels; another name changes nothing.
inline SSrmHrEvent srm_hr_save_written(SSrmHandReload& h, const char* name, bool actor_present)
{
	char n[260];
	srm_hr_normalise(n, name);
	if (h.span && h.window_open) {
		if (!actor_present)
			return SSrmHrEvent();
		h.dead_save = true;
		h.dead_kept = false;
		for (int i = 0; i < 260; ++i)
			h.save_name[i] = n[i];
		return SSrmHrEvent(SRM_HR_DEAD_SAVE, SRM_HR_WHY_NONE);
	}
	if (!srm_hr_same_name(n, h.save_name))
		return SSrmHrEvent();
	if (h.span && h.dead_save) {
		h.span = false;
		h.dead_save = false;
		h.dead_kept = false;
		return SSrmHrEvent(SRM_HR_CANCEL, SRM_HR_WHY_SAVE_AFTER_CLOSE);
	}
	h.dead_kept = false;			// a live save replaced the dead file of an ended span
	return SSrmHrEvent();
}

// Game:QuickLoad of 'name', after saved_name is read and before the objects are removed. igt is in-out. A confirm
// assigns igt = igt_base and fills *removed (what was removed; may be null). Every enabled call ends with a
// new window (the load is a reset point), based at the clock after the call. why_not: the skip reason when
// can_apply is false (SRM_HR_WHY_NO_RUN or SRM_HR_WHY_FINISHED).
inline SSrmHrEvent srm_hr_quick_load(SSrmHandReload& h, SSrmClock& igt, bool enabled, bool can_apply, const char* name,
	uint32_t game_ms, SSrmClock* removed, int why_not = SRM_HR_WHY_NO_RUN)
{
	if (removed)
		removed->reset();
	char n[260];
	srm_hr_normalise(n, name);
	const bool same = srm_hr_same_name(n, h.save_name);
	SSrmHrEvent ev;
	if (!enabled) {					// suspended: nothing applies, no window until the next reset point
		const bool dead_file = same && (h.dead_save || h.dead_kept);
		srm_hr_end_span(h);
		h.dead_kept = false;
		h.new_level = false;
		if (dead_file)
			ev = SSrmHrEvent(SRM_HR_SKIP, SRM_HR_WHY_SUSPENDED);
		return ev;
	}
	if (h.span && h.dead_save && same) {
		const bool within = h.window_open || uint32_t(game_ms - h.close_ms) <= uint32_t(SRM_HAND_RELOAD_LIVE_MS);
		if (!within) {
			srm_hr_end_span(h);
			ev = SSrmHrEvent(SRM_HR_CANCEL, SRM_HR_WHY_LIVE_TIMEOUT);
		} else if (can_apply) {
			if (removed) {
				removed->wall_seconds = igt.wall_seconds - h.igt_base.wall_seconds;
				removed->tick_ms = igt.tick_ms - h.igt_base.tick_ms;
			}
			igt = h.igt_base;		// assignment, not subtraction
			h.span = false;
			h.window_open = false;
			h.dead_save = false;
			ev = SSrmHrEvent(SRM_HR_CONFIRM, SRM_HR_WHY_DEAD_SAVE);
		} else {
			srm_hr_end_span(h);
			ev = SSrmHrEvent(SRM_HR_SKIP, why_not);
		}
	} else if (h.span && h.dead_save) {
		srm_hr_end_span(h);
		ev = SSrmHrEvent(SRM_HR_CANCEL, SRM_HR_WHY_OTHER_LOAD);
	} else if (!h.span && h.dead_kept && same) {
		ev = SSrmHrEvent(SRM_HR_SKIP, SRM_HR_WHY_CANCELLED);
	}
	srm_hr_open_window(h, igt);
	if (ev.code == SRM_HR_NONE)
		ev = SSrmHrEvent(SRM_HR_OPEN, SRM_HR_WHY_QUICK_LOAD);
	ev.opened = true;
	return ev;
}

// BeginRun and ResetState: inside a span the copy follows the fresh clock.
inline void srm_hr_rebase(SSrmHandReload& h, const SSrmClock& igt)
{
	if (h.span)
		h.igt_base = igt;
}

// Drops the span (split, skip, undo, final split, suspend, quickhardload's own save). new_level stays: the
// next scheduler point still opens a window, based at the current clock.
inline SSrmHrEvent srm_hr_cancel(SSrmHandReload& h)
{
	if (!h.span)
		return SSrmHrEvent();
	srm_hr_end_span(h);
	return SSrmHrEvent(SRM_HR_CANCEL, SRM_HR_WHY_EXPLICIT);
}

// The Pripyat exit hold (manual 5.1): the stadium cutscene's warp point on l11_pripyat and the half side of the cube
// around it. Once the actor stands in the cube, IGT stops until the next load or level change.
static const float SRM_PRI_EXIT_X = 33.459f, SRM_PRI_EXIT_Y = -0.683f, SRM_PRI_EXIT_Z = 463.038f, SRM_PRI_EXIT_HALF = 0.75f;

// True when the point is inside the cube; the faces count as inside.
inline bool srm_pri_exit_box_contains(float x, float y, float z)
{
	return fabsf(x - SRM_PRI_EXIT_X) <= SRM_PRI_EXIT_HALF &&
		fabsf(y - SRM_PRI_EXIT_Y) <= SRM_PRI_EXIT_HALF &&
		fabsf(z - SRM_PRI_EXIT_Z) <= SRM_PRI_EXIT_HALF;
}

// What one timer frame did to the Pripyat exit hold latch.
enum ESrmPriExitHoldEvent { eSrmPriExitNone, eSrmPriExitOn, eSrmPriExitOffUnloaded, eSrmPriExitOffLevel };

// One timer frame of the latch; hold is updated. Drops are checked before the set, and a frame that drops does not
// set. The set needs a ready level that is l11_pripyat, the actor in the cube and the timer not suspended.
inline ESrmPriExitHoldEvent srm_pri_exit_hold_step(bool& hold, bool level_ready, bool on_pripyat, bool actor_in_box, bool suspended)
{
	if (hold) {
		if (!level_ready) {
			hold = false;
			return eSrmPriExitOffUnloaded;
		}
		if (!on_pripyat) {
			hold = false;
			return eSrmPriExitOffLevel;
		}
		return eSrmPriExitNone;
	}
	if (level_ready && on_pripyat && actor_in_box && !suspended) {
		hold = true;
		return eSrmPriExitOn;
	}
	return eSrmPriExitNone;
}

// The word the log prints after why= for a latch event.
inline const char* srm_pri_exit_event_why(ESrmPriExitHoldEvent e)
{
	return e == eSrmPriExitOn ? "box" : e == eSrmPriExitOffUnloaded ? "unloaded" : e == eSrmPriExitOffLevel ? "level" : "-";
}

#endif // SPEEDRUN_TIMER_MATH_H
