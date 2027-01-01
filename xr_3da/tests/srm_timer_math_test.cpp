// Standalone unit test for SpeedrunTimerMath.h (not part of any vcxproj).
// Build it with x87 double math, as the engine does it (the cases 8 to 12 need it), from Git Bash at the
// root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_test.bat srm_timer_math_test /arch:IA32" && intermediate/tas_tests_bin/srm_timer_math_test.exe
//
// It must also pass optimized, with "/O2 /arch:IA32" and with the engine's flags "/O2 /arch:SSE" in place
// of "/arch:IA32".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <xmmintrin.h>
#include "SpeedrunTimerMath.h"

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

// A small deterministic generator (xorshift32), so every run tests the same stretches.
static uint32_t g_rng = 0x12345678u;
static uint32_t next_u32()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}

static double random_wall(double lo, double hi)
{
	return lo + (hi - lo) * (double(next_u32()) / 4294967295.0);
}

static SSrmStretch make_stretch(double wall, uint32_t prev_tick_ms, bool prev_lockstep, bool load_gap)
{
	SSrmStretch s;
	s.wall_seconds = wall;
	s.prev_tick_ms = prev_tick_ms;
	s.prev_lockstep = prev_lockstep;
	s.load_gap = load_gap;
	return s;
}

// The display's expression (format_time_value in SpeedrunTimer.cpp): whole units of 1/factor second.
// The inputs pass through volatiles, so nothing is folded at compile time.
static uint64_t hud_units(double seconds, uint32_t factor)
{
	volatile double s = seconds;
	volatile double f = double(factor);
	return (uint64_t)floor(s * f + 1e-6);
}

// A replica of the arithmetic of try_parse_time_value (SpeedrunTimer.cpp) for "M:SS.fff": strtod per part,
// total = total * 60.0 + component, at the precision in force when it is called.
static double parse_reference_replica(const char* text)
{
	volatile double total = 0.0;
	const char* part = text;
	for (;;) {
		char* end = 0;
		const double component = strtod(part, &end);
		total = total * 60.0 + component;
		if (!end || *end != ':')
			break;
		part = end + 1;
	}
	return total;
}

static bool same_double(double a, double b)
{
	return memcmp(&a, &b, sizeof(double)) == 0;
}

// The kinds of timer frame used by the switch sequences of the plan (section 3.2).
enum EFrameKind
{
	ePlay,		// outside lockstep
	eTick,		// lockstep, a tick advanced (10 ms)
	ePause,		// lockstep, no tick
};

struct SFrame
{
	EFrameKind	kind;
	bool		load_before;	// a loading title was shown between the previous frame and this one
	double		wall;			// the wall time of the stretch that ends on this frame
};

// Runs the frames after an earlier frame of kind 'first' and credits each stretch with the gate open.
static void run_sequence(EFrameKind first, const SFrame* frames, int count, SSrmClock& rta, SSrmClock& igt)
{
	EFrameKind prev = first;
	for (int i = 0; i < count; ++i) {
		const uint32_t prev_tick_ms = (prev == eTick) ? 10u : 0u;
		const bool prev_lockstep = (prev != ePlay);
		srm_credit(rta, igt, make_stretch(frames[i].wall, prev_tick_ms, prev_lockstep, frames[i].load_before), true);
		prev = frames[i].kind;
	}
}

// ---------------------------------------------------------------------------------------------------------
// Hand hard reload (srm_hr_*): the sections of the plan 2026-11-26-timer-hand-hardreload, with the rulings
// T2 (cancel on a later save only for the same name, srm_hr_cancel keeps new_level, the skip event).
// ---------------------------------------------------------------------------------------------------------

static bool clock_same(const SSrmClock& a, const SSrmClock& b)
{
	return same_double(a.wall_seconds, b.wall_seconds) && a.tick_ms == b.tick_ms;
}

// A timer frame loop: RTA, IGT and the raw IGT (srm_credit_raw), the hand reload state and the game clock.
// ref_* is the plain running sum of RTA (what srm_credit adds, in the same order).
struct SHrSim
{
	SSrmClock		rta, igt, raw;
	SSrmHandReload	h;
	uint32_t		game_ms;
	double			ref_wall;
	uint64_t		ref_tick;

	SHrSim() : game_ms(5000), ref_wall(0.0), ref_tick(0) {}

	// A run is going with these clocks (the raw clock equals IGT until a confirm).
	void start(double igt_wall, uint64_t igt_tick, double rta_wall, uint64_t rta_tick)
	{
		igt.reset(); igt.wall_seconds = igt_wall; igt.tick_ms = igt_tick;
		raw = igt;
		rta.reset(); rta.wall_seconds = rta_wall; rta.tick_ms = rta_tick;
		ref_wall = rta_wall; ref_tick = rta_tick;
	}
	void credit(const SSrmStretch& s, bool open = true)
	{
		srm_credit(rta, igt, s, open);
		srm_credit_raw(raw, s, open);
		volatile double w = ref_wall;
		w = w + s.wall_seconds;		// RTA is the raw wall clock in every case, ticks included
		ref_wall = w;
	}
	void play(double wall)		{ credit(make_stretch(wall, 0, false, false)); }
	void load_gap(double wall)	{ credit(make_stretch(wall, 0, false, true)); }
	void tick()					{ credit(make_stretch(0.02, 10, true, false)); }	// a lockstep tick of 10 ms
	SSrmHrEvent point(bool paused, bool actor, bool enabled = true)
	{
		return srm_hr_scheduler_point(h, igt, enabled, paused, actor, game_ms);
	}
	SSrmHrEvent quick_load(const char* name, SSrmClock* removed = 0, bool can_apply = true, bool enabled = true,
		int why_not = SRM_HR_WHY_NO_RUN)
	{
		return srm_hr_quick_load(h, igt, enabled, can_apply, name, game_ms, removed, why_not);
	}
	bool raw_equals_igt() const	{ return clock_same(raw, igt); }
	bool rta_is_plain_sum() const
	{
		return same_double(rta.wall_seconds, ref_wall) && rta.tick_ms == ref_tick;
	}
};

// The level load and the hard reload by hand up to the dead save: F1 opens, paused frames, the save in the
// window, the unpause that closes it. Returns with the window closed at s.game_ms.
static void hr_to_closed_window(SHrSim& s, int paused_frames, double* walls_out = 0, int* count_out = 0)
{
	int n = 0;
	s.point(false, false);						// F1: the window opens
	const double first = 0.021;
	s.play(first);
	if (walls_out) walls_out[n] = first;
	++n;
	s.point(true, false);
	for (int i = 0; i < paused_frames; ++i) {
		const double w = 0.0071 + 0.00031 * double(i);
		s.play(w);
		if (walls_out) walls_out[n] = w;
		++n;
		s.point(true, true);					// paused: the window stays open
	}
	srm_hr_save_written(s.h, "QuickSave.sav", true);
	const double unpause = 0.0557;
	s.play(unpause);
	if (walls_out) walls_out[n] = unpause;
	++n;
	s.game_ms += 17;
	s.point(false, true);						// the pass that closes the window
	if (count_out) *count_out = n;
}

static void run_hand_reload_tests()
{
	char buf[256];

	// h1. Timed one-input-frame form, run going, base 3600 s at 24 bits: IGT equals base, RTA is the plain sum.
	{
		SHrSim s;
		s.start(3600.337, 0, 3712.5, 0);
		const SSrmClock base = s.igt;
		srm_hr_level_new(s.h);
		double walls[64]; int n = 0;
		hr_to_closed_window(s, 13, walls, &n);
		check(s.h.span && !s.h.window_open && s.h.dead_save, "h1: span alive, window closed, dead save held");
		s.play(0.0191); s.game_ms += 19;		// live frames inside the bound
		s.play(0.0132); s.game_ms += 13;
		s.play(0.0148); s.game_ms += 15;
		check(s.igt.wall_seconds > base.wall_seconds, "h1: IGT grew before the reload");
		const SSrmClock rta_before = s.rta;
		SSrmClock removed;
		SSrmHrEvent ev = s.quick_load("quicksave", &removed);
		check(ev.code == SRM_HR_CONFIRM, "h1: quick load of the dead save confirms");
		check(clock_same(s.igt, base), "h1: IGT equals the base bit for bit (3600 s, 24-bit x87)");
		check(clock_same(s.rta, rta_before) && s.rta_is_plain_sum(), "h1: RTA untouched and the plain sum");
		check(removed.wall_seconds > 0.1 && removed.tick_ms == 0, "h1: removed amount is the credited wall time");
		check(ev.opened && s.h.span && s.h.window_open && !s.h.dead_save, "h1: a new window opens at the quick load");
		check(clock_same(s.h.igt_base, s.igt), "h1: the new window's base is the clock after the confirm");

		// Why assignment: subtracting the stretches from the raw clock does not give the base back at 24 bits.
		volatile double sub = s.raw.wall_seconds;
		for (int i = n - 1; i >= 0; --i) sub = sub - walls[i];
		sprintf(buf, "h1: subtraction would give %.6f, base is %.6f (assignment is needed)", (double)sub, base.wall_seconds);
		check(!same_double(sub, base.wall_seconds), buf);
	}

	// h2. Still-paused form: 12 paused stretches, the load comes from the paused state.
	{
		SHrSim s;
		s.start(3600.5, 0, 3601.0, 0);
		const SSrmClock base = s.igt;
		srm_hr_level_new(s.h);
		s.point(false, false);
		s.play(0.6);
		s.point(true, false);
		for (int i = 0; i < 12; ++i) { s.play(0.0083 + 0.0001 * i); s.point(true, true); }
		srm_hr_save_written(s.h, "x", true);
		for (int i = 0; i < 3; ++i) { s.play(0.011); s.point(true, true); }	// still paused: no close
		check(s.h.window_open && s.h.dead_save && s.h.span, "h2: still paused: the window is still open");
		SSrmHrEvent ev = s.quick_load("x");
		check(ev.code == SRM_HR_CONFIRM && clock_same(s.igt, base), "h2: confirm from the paused state: IGT = base");
		check(s.rta_is_plain_sum(), "h2: RTA is the plain sum");
	}

	// h3. The load key comes later: live stretches inside B are all removed.
	{
		SHrSim s;
		s.start(3600.25, 0, 3600.25, 0);
		const SSrmClock base = s.igt;
		srm_hr_level_new(s.h);
		SSrmClock removed;
		hr_to_closed_window(s, 4);
		for (int i = 0; i < 20; ++i) { s.play(0.0161); s.game_ms += 47; }	// 940 ms of live game clock
		SSrmHrEvent ev = s.quick_load("quicksave", &removed);
		check(ev.code == SRM_HR_CONFIRM && clock_same(s.igt, base), "h3: live stretches inside B: all removed");
		check(s.raw.wall_seconds > s.igt.wall_seconds, "h3: the raw clock kept them");
	}

	// h4. The bound: exactly B confirms; B + 1 expires at the scheduler point and cancels at the quick load.
	{
		const uint32_t starts[] = { 5000u, 0xFFFFFF00u };	// the second one wraps the 32-bit game clock
		for (int w = 0; w < 2; ++w) {
			{	// exactly B
				SHrSim s; s.game_ms = starts[w];
				s.start(3600.0, 0, 3600.0, 0);
				const SSrmClock base = s.igt;
				srm_hr_level_new(s.h);
				hr_to_closed_window(s, 2);
				const uint32_t close_ms = s.game_ms;
				s.play(0.5);
				s.game_ms = close_ms + SRM_HAND_RELOAD_LIVE_MS;
				SSrmHrEvent pe = s.point(false, true);
				check(pe.code == SRM_HR_NONE && s.h.span, "h4: a scheduler point at exactly B keeps the span");
				SSrmHrEvent ev = s.quick_load("quicksave");
				check(ev.code == SRM_HR_CONFIRM && clock_same(s.igt, base), "h4: quick load at exactly B confirms");
			}
			{	// B + 1, a scheduler point in between
				SHrSim s; s.game_ms = starts[w];
				s.start(3600.0, 0, 3600.0, 0);
				srm_hr_level_new(s.h);
				hr_to_closed_window(s, 2);
				const uint32_t close_ms = s.game_ms;
				s.play(0.5);
				s.game_ms = close_ms + SRM_HAND_RELOAD_LIVE_MS + 1;
				SSrmHrEvent pe = s.point(false, true);
				check(pe.code == SRM_HR_EXPIRE && pe.why == SRM_HR_WHY_LIVE_TIMEOUT && !s.h.span, "h4: B + 1: expire at the scheduler point");
				const SSrmClock before = s.igt;
				SSrmHrEvent ev = s.quick_load("quicksave");
				check(ev.code == SRM_HR_SKIP && ev.why == SRM_HR_WHY_CANCELLED && clock_same(s.igt, before), "h4: quick load after the expiry: skip(cancelled), clock untouched");
				check(s.raw_equals_igt(), "h4: IGT equals raw after the expiry");
			}
			{	// B + 1, no scheduler point before the quick load
				SHrSim s; s.game_ms = starts[w];
				s.start(3600.0, 0, 3600.0, 0);
				srm_hr_level_new(s.h);
				hr_to_closed_window(s, 2);
				const uint32_t close_ms = s.game_ms;
				s.play(0.5);
				s.game_ms = close_ms + SRM_HAND_RELOAD_LIVE_MS + 1;
				const SSrmClock before = s.igt;
				SSrmHrEvent ev = s.quick_load("quicksave");
				check(ev.code == SRM_HR_CANCEL && ev.why == SRM_HR_WHY_LIVE_TIMEOUT && clock_same(s.igt, before),
					"h4: B + 1 at the quick load: cancel, clock untouched");
				check(ev.opened && s.h.span && s.h.window_open, "h4: a new window opens after the cancel");
			}
		}
	}

	// h5. A run begins inside the span (re-base at BeginRun, the stretch [U, U+1), live stretches): zero clock.
	{
		SHrSim s;
		s.start(250.75, 0, 250.75, 0);					// leftover clocks of an earlier run: not going
		srm_hr_level_new(s.h);
		s.point(false, false);							// F1: the copy holds 250.75 s
		s.play(0.6); s.point(true, false);
		for (int i = 0; i < 5; ++i) { s.play(0.009); s.point(true, true); }
		// BeginRun on the unpause: the clock restarts, then the re-base
		s.igt.reset(); s.raw.reset();
		srm_hr_rebase(s.h, s.igt);
		check(clock_same(s.h.igt_base, s.igt) && s.h.igt_base.wall_seconds == 0.0, "h5: BeginRun re-bases the copy to the zero clock");
		srm_hr_save_written(s.h, "q", true);
		s.play(0.0557);									// [U, U+1)
		s.game_ms += 11; s.point(false, true);
		s.play(0.02); s.game_ms += 25;
		s.play(0.013); s.game_ms += 14;
		check(s.igt.wall_seconds > 0.0, "h5: IGT counted since the begin");
		SSrmHrEvent ev = s.quick_load("q");
		check(ev.code == SRM_HR_CONFIRM && s.igt.wall_seconds == 0.0 && s.igt.tick_ms == 0, "h5: confirm gives the zero clock");
	}

	// h6. ResetState inside the span, then BeginRun: the same.
	{
		SHrSim s;
		s.start(77.0, 0, 77.0, 0);
		srm_hr_level_new(s.h);
		s.point(false, false);
		s.play(0.4); s.point(true, false);
		s.igt.reset(); s.raw.reset(); srm_hr_rebase(s.h, s.igt);	// ResetState
		for (int i = 0; i < 3; ++i) { s.play(0.01); s.point(true, true); }
		s.igt.reset(); s.raw.reset(); srm_hr_rebase(s.h, s.igt);	// BeginRun
		srm_hr_save_written(s.h, "q", true);
		s.play(0.0551);
		s.game_ms += 12; s.point(false, true);
		s.play(0.0213); s.game_ms += 21;
		SSrmHrEvent ev = s.quick_load("q");
		check(ev.code == SRM_HR_CONFIRM && s.igt.wall_seconds == 0.0 && s.igt.tick_ms == 0, "h6: ResetState then BeginRun: confirm gives the zero clock");
	}

	// h7. No dead save: the close drops the span; a later quick load changes nothing and opens a new window.
	{
		SHrSim s;
		s.start(3600.125, 0, 3600.125, 0);
		srm_hr_level_new(s.h);
		s.point(false, false);
		s.play(0.5);
		SSrmHrEvent ev = s.point(false, true);
		check(ev.code == SRM_HR_CLOSE && ev.why == SRM_HR_WHY_NO_DEAD_SAVE && !s.h.span && !s.h.window_open, "h7: close without a dead save drops the span");
		s.play(0.3); s.game_ms += 300;
		const SSrmClock before = s.igt;
		ev = s.quick_load("quicksave");
		check(ev.code == SRM_HR_OPEN && ev.why == SRM_HR_WHY_QUICK_LOAD && ev.opened, "h7: a quick load opens a new window");
		check(clock_same(s.igt, before) && s.raw_equals_igt(), "h7: the quick load changes nothing");
		check(s.h.span && s.h.window_open && !s.h.dead_save && clock_same(s.h.igt_base, s.igt), "h7: the new window's base is the current IGT");
	}

	// h8. A save after the window closed: the same name cancels; another name leaves the dead file and the span.
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		hr_to_closed_window(s, 3);
		SSrmHrEvent ev = srm_hr_save_written(s.h, "quicksave", true);
		check(ev.code == SRM_HR_CANCEL && ev.why == SRM_HR_WHY_SAVE_AFTER_CLOSE && !s.h.span, "h8: a later save of the same name cancels");
		s.play(0.2);
		ev = s.quick_load("quicksave");
		check(ev.code == SRM_HR_OPEN && s.raw_equals_igt(), "h8: the quick load after the cancel changes nothing");
	}
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		const SSrmClock base = s.igt;
		srm_hr_level_new(s.h);
		hr_to_closed_window(s, 3);
		SSrmHrEvent ev = srm_hr_save_written(s.h, "marek_autosave", true);	// a periodic autosave under another name
		check(ev.code == SRM_HR_NONE && s.h.span && s.h.dead_save, "h8: a save under another name leaves the span alone");
		s.play(0.1); s.game_ms += 100;
		ev = s.quick_load("QUICKSAVE");
		check(ev.code == SRM_HR_CONFIRM && clock_same(s.igt, base), "h8: the dead save still confirms after the other save");
	}
	{
		// The expired dead file is overwritten by a live save of its name: nothing to report at a later load.
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		hr_to_closed_window(s, 3);
		s.game_ms += 2000;
		s.play(0.5);
		SSrmHrEvent ev = s.point(false, true);
		check(ev.code == SRM_HR_EXPIRE, "h8: expired");
		ev = srm_hr_save_written(s.h, "quicksave", true);
		check(ev.code == SRM_HR_NONE, "h8: a live save after the expiry is no event");
		ev = s.quick_load("quicksave");
		check(ev.code == SRM_HR_OPEN, "h8: the load of the overwritten file is an ordinary quick load");
	}

	// h9. Another name loaded cancels; the name is normalised (case, ".sav").
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		hr_to_closed_window(s, 3);
		s.play(0.2); s.game_ms += 100;
		const SSrmClock before = s.igt;
		SSrmHrEvent ev = s.quick_load("marek_autosave");
		check(ev.code == SRM_HR_CANCEL && ev.why == SRM_HR_WHY_OTHER_LOAD && clock_same(s.igt, before) && ev.opened,
			"h9: a load of another name cancels, clock untouched, a new window opens");
	}
	{
		const char* forms[] = { "quicksave", "QUICKSAVE", "QuickSave.sav", "quicksave.SAV" };
		bool ok = true;
		for (int i = 0; i < 4; ++i) {
			SHrSim s;
			s.start(3600.0, 0, 3600.0, 0);
			const SSrmClock base = s.igt;
			srm_hr_level_new(s.h);
			s.point(false, false);
			s.play(0.3);
			srm_hr_save_written(s.h, forms[i], true);
			for (int j = 0; j < 4; ++j) {
				SHrSim t = s;
				SSrmHrEvent ev = t.quick_load(forms[j]);
				if (ev.code != SRM_HR_CONFIRM || !clock_same(t.igt, base)) ok = false;
			}
		}
		check(ok, "h9: names compare in lower case without the .sav suffix");
	}

	// h10. Level new cancels; the next scheduler point opens; actor present and unpaused: open and close in one call.
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		hr_to_closed_window(s, 3);
		SSrmHrEvent ev = srm_hr_level_new(s.h);
		check(ev.code == SRM_HR_CANCEL && ev.why == SRM_HR_WHY_LEVEL_NEW && !s.h.span && s.h.new_level, "h10: level new cancels the span and waits for its F1");
		s.play(0.7);
		ev = s.point(false, true);
		check(ev.code == SRM_HR_CLOSE && ev.opened && !s.h.span && !s.h.new_level, "h10: actor present and unpaused: opened and closed in one call");
		SHrSim t;
		t.start(5.0, 0, 5.0, 0);
		srm_hr_level_new(t.h);
		ev = t.point(false, false);
		check(ev.code == SRM_HR_OPEN && ev.why == SRM_HR_WHY_LEVEL_NEW && ev.opened && t.h.window_open && !t.h.new_level && clock_same(t.h.igt_base, t.igt),
			"h10: the next scheduler point opens (copy of IGT)");
	}

	// h11. Paused points and unpaused points without an actor keep W open; unpaused with an actor closes.
	{
		SHrSim s;
		s.start(10.0, 0, 10.0, 0);
		srm_hr_level_new(s.h);
		s.point(false, false);
		check(s.h.window_open, "h11: open after F1");
		s.point(true, true); s.point(true, false); s.point(false, false); s.point(false, false);
		check(s.h.window_open && s.h.span, "h11: paused points and unpaused points without actor keep W open");
		SSrmHrEvent ev = s.point(false, true);
		check(ev.code == SRM_HR_CLOSE && !s.h.window_open, "h11: unpaused with an actor closes");
	}

	// h12. Same-level window: a quick load opens, a dead save, the second quick load confirms and opens again.
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		s.play(2.0);
		SSrmHrEvent ev = s.quick_load("a");
		check(ev.code == SRM_HR_OPEN && s.h.window_open, "h12: the first quick load opens a window");
		const SSrmClock base = s.igt;
		s.point(false, false); s.point(false, false);	// the passes after a quick load run without an actor
		s.play(0.04);
		s.point(true, true);
		s.play(0.012);
		srm_hr_save_written(s.h, "a", true);
		s.play(0.05);
		s.game_ms += 10; s.point(false, true);
		s.play(0.03); s.game_ms += 30;
		ev = s.quick_load("a");
		check(ev.code == SRM_HR_CONFIRM && clock_same(s.igt, base) && ev.opened && s.h.window_open && !s.h.dead_save,
			"h12: the second quick load confirms and opens again");
		check(clock_same(s.h.igt_base, s.igt), "h12: base of the new window");
	}

	// h13. Lockstep: the F1 tick and the live ticks are removed, RTA tick_ms unchanged.
	{
		SHrSim s;
		s.start(0.0, 360000, 0.0, 360000);		// one hour of ticks
		const SSrmClock base = s.igt;
		srm_hr_level_new(s.h);
		s.point(false, false);
		s.tick();								// F1's tick
		s.point(true, false);
		s.credit(make_stretch(0.03, 0, true, false));	// a lockstep frame without a tick
		s.point(true, true);
		srm_hr_save_written(s.h, "movie", true);
		s.tick(); s.game_ms += 10; s.point(false, true);
		for (int i = 0; i < 5; ++i) { s.tick(); s.game_ms += 10; }
		const uint64_t rta_tick_before = s.rta.tick_ms;
		SSrmClock removed;
		SSrmHrEvent ev = s.quick_load("movie", &removed);
		check(ev.code == SRM_HR_CONFIRM && clock_same(s.igt, base), "h13: lockstep: IGT back to the F1 value");
		check(s.igt.tick_ms == 360000 && removed.tick_ms == 70, "h13: 7 ticks removed (F1's, the close pass's and 5 live)");
		check(s.rta.tick_ms == rta_tick_before && s.rta_is_plain_sum(), "h13: RTA tick_ms unchanged by the confirm");
		check(s.raw.tick_ms == s.igt.tick_ms + 70, "h13: raw keeps the ticks");
	}

	// h14. The quickhardload shape: all stretches are load gaps; confirm leaves the clock bitwise equal; with the cancel no confirm.
	{
		SHrSim s;
		s.start(3600.5, 0, 3700.5, 0);
		const SSrmClock base = s.igt;
		srm_hr_level_new(s.h);
		s.point(false, false);
		s.load_gap(1.7);
		s.point(true, false);
		srm_hr_save_written(s.h, "hard", true);
		s.load_gap(0.9);
		s.point(false, true);
		s.load_gap(1.2);
		SSrmHrEvent ev = s.quick_load("hard");
		check(ev.code == SRM_HR_CONFIRM && clock_same(s.igt, base) && s.raw_equals_igt(), "h14: load gaps only: confirm leaves the clock bitwise equal");
		check(s.rta_is_plain_sum(), "h14: RTA has the load gaps");
	}
	{
		SHrSim s;
		s.start(3600.5, 0, 3700.5, 0);
		srm_hr_level_new(s.h);
		s.point(false, false);
		s.load_gap(1.7);
		s.point(true, false);
		SSrmHrEvent ev = srm_hr_cancel(s.h);
		check(ev.code == SRM_HR_CANCEL && ev.why == SRM_HR_WHY_EXPLICIT && !s.h.span, "h14: srm_hr_cancel before its save");
		ev = srm_hr_save_written(s.h, "hard", true);
		check(ev.code == SRM_HR_NONE, "h14: the save after the cancel is no event");
		s.load_gap(0.9);
		const SSrmClock before = s.igt;
		ev = s.quick_load("hard");
		check(ev.code == SRM_HR_OPEN && clock_same(s.igt, before), "h14: with the cancel no confirm");
	}

	// h15. A split cancels; disabled cancels and clears new_level, no window after the re-enable; cancel keeps new_level.
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		hr_to_closed_window(s, 3);
		SSrmHrEvent ev = srm_hr_cancel(s.h);
		check(ev.code == SRM_HR_CANCEL && !s.h.span && !s.h.dead_save, "h15: split cancel ends the span");
		const SSrmClock before = s.igt;
		ev = s.quick_load("quicksave");
		check(ev.code == SRM_HR_SKIP && ev.why == SRM_HR_WHY_CANCELLED && clock_same(s.igt, before), "h15: a dead-save reload after a cancel logs skip(cancelled)");
	}
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		SSrmHrEvent ev = s.point(false, false, false);			// disabled at F1
		check(ev.code == SRM_HR_NONE && !s.h.new_level && !s.h.span && !s.h.window_open, "h15: disabled clears new_level, no window");
		ev = s.point(false, false, true);
		check(ev.code == SRM_HR_NONE && !s.h.span && !s.h.window_open, "h15: no window after the re-enable");
		// disabled while a span is alive
		SHrSim t;
		t.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(t.h);
		hr_to_closed_window(t, 3);
		const SSrmClock before = t.igt;
		ev = t.point(false, true, false);
		check(ev.code == SRM_HR_CANCEL && ev.why == SRM_HR_WHY_SUSPENDED && !t.h.span && clock_same(t.igt, before), "h15: disabled cancels the span, clock untouched");
		ev = t.quick_load("quicksave", 0, true, false);
		check(ev.code == SRM_HR_SKIP && ev.why == SRM_HR_WHY_SUSPENDED && !ev.opened && !t.h.span && clock_same(t.igt, before),
			"h15: disabled quick load of the dead save: skip(suspended), no window");
		ev = t.quick_load("other", 0, true, false);
		check(ev.code == SRM_HR_NONE && !ev.opened && !t.h.window_open, "h15: disabled quick load of another save: nothing");
	}
	{
		// srm_hr_cancel keeps new_level: level new, cancel, scheduler point: the window is open, base = current IGT.
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		SSrmHrEvent ev = srm_hr_cancel(s.h);
		check(ev.code == SRM_HR_NONE && s.h.new_level, "h15: cancel keeps new_level");
		s.play(0.25);
		ev = s.point(false, false);
		check(ev.code == SRM_HR_OPEN && s.h.window_open && s.h.span && clock_same(s.h.igt_base, s.igt), "h15: the scheduler point opens the window with base = the current IGT");
	}

	// h16. A save in W without an actor is ignored.
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		s.point(false, false);
		SSrmHrEvent ev = srm_hr_save_written(s.h, "quicksave", false);
		check(ev.code == SRM_HR_NONE && !s.h.dead_save, "h16: a save in W without an actor is ignored");
		s.play(0.3);
		s.point(false, true);
		check(!s.h.span, "h16: W closes without a dead save");
	}

	// h17. Skip: a quick load of the dead save with can_apply == false leaves the clock and opens a new window.
	{
		const int whys[] = { SRM_HR_WHY_NO_RUN, SRM_HR_WHY_FINISHED };
		for (int i = 0; i < 2; ++i) {
			SHrSim s;
			s.start(3600.0, 0, 3600.0, 0);
			srm_hr_level_new(s.h);
			hr_to_closed_window(s, 3);
			s.play(0.1); s.game_ms += 90;
			const SSrmClock before = s.igt;
			SSrmClock removed;
			SSrmHrEvent ev = s.quick_load("quicksave", &removed, false, true, whys[i]);
			check(ev.code == SRM_HR_SKIP && ev.why == whys[i], "h17: skip carries why");
			check(clock_same(s.igt, before) && s.raw_equals_igt(), "h17: clock untouched");
			check(removed.wall_seconds == 0.0 && removed.tick_ms == 0, "h17: nothing removed");
			check(ev.opened && s.h.span && s.h.window_open && !s.h.dead_save && clock_same(s.h.igt_base, s.igt), "h17: a new window opens (base = current IGT)");
		}
	}
	{	// A quick load of another save with can_apply == false is no skip.
		SHrSim s;
		s.start(1.0, 0, 1.0, 0);
		srm_hr_level_new(s.h);
		hr_to_closed_window(s, 2);
		SSrmHrEvent ev = s.quick_load("other", 0, false, true, SRM_HR_WHY_FINISHED);
		check(ev.code == SRM_HR_CANCEL && ev.why == SRM_HR_WHY_OTHER_LOAD, "h17: another save with can_apply false: the plain cancel");
	}

	// h18. Raw clock: no confirm -> IGT bitwise equals raw on every step; confirm -> raw minus IGT is the removed amount.
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		bool same = true;
		srm_hr_level_new(s.h);
		for (int i = 0; i < 200; ++i) {
			const double w = random_wall(0.001, 0.05);
			const bool open = (next_u32() & 7u) != 0;
			s.credit(make_stretch(w, 0, false, false), open);
			if (!s.raw_equals_igt()) same = false;
			if (i == 20) s.point(false, false);
			if (i == 25) srm_hr_save_written(s.h, "r", true);
			if (i == 30) s.point(false, true);
			s.game_ms += 30;
			if (i == 150) { SSrmHrEvent ev = s.quick_load("r"); if (ev.code != SRM_HR_CANCEL) same = false; }
		}
		check(same, "h18: no confirm: IGT bitwise equals raw on every step (200 random stretches, gate toggles)");
	}
	{
		SHrSim s;
		s.start(3600.0, 0, 3600.0, 0);
		srm_hr_level_new(s.h);
		s.point(false, false);
		const SSrmClock base = s.igt;
		srm_hr_save_written(s.h, "r", true);
		for (int i = 0; i < 30; ++i) {
			s.credit(make_stretch(random_wall(0.002, 0.06), 0, false, false), (next_u32() & 3u) != 0);
			s.game_ms += 3;
			s.point(false, true);
		}
		const SSrmClock igt_before = s.igt;
		SSrmClock removed;
		SSrmHrEvent ev = s.quick_load("r", &removed);
		check(ev.code == SRM_HR_CONFIRM && clock_same(s.igt, base), "h18: confirm: IGT = base");
		const double diff = s.raw.wall_seconds - s.igt.wall_seconds;
		check(fabs(diff - removed.wall_seconds) < 2e-3 && fabs(removed.wall_seconds - (igt_before.wall_seconds - base.wall_seconds)) < 2e-3,
			"h18: confirm: raw minus IGT is the removed amount (within 24-bit rounding)");
	}
}

int main()
{
	char buf[256];

	// 1. Play identity: outside lockstep the new rule adds exactly what the two old lines added.
	{
		SSrmClock rta, igt;
		double old_rta = 0.0, old_igt = 0.0;
		bool same = true;
		for (int i = 0; i < 10000; ++i) {
			const double wall = random_wall(0.0, 0.25);
			const bool open = (next_u32() & 1u) != 0;
			old_rta += wall;
			if (open) old_igt += wall;
			srm_credit(rta, igt, make_stretch(wall, 0, false, false), open);
			if (!same_double(rta.wall_seconds, old_rta) || !same_double(igt.wall_seconds, old_igt) ||
				!same_double(rta.seconds(), old_rta) || !same_double(igt.seconds(), old_igt))
				same = false;
		}
		check(same, "play identity: 10000 random stretches give the old two doubles bit for bit");
		check(rta.tick_ms == 0 && igt.tick_ms == 0, "play identity: no ticks counted");
	}

	// 2. Tick exactness at any frame rate.
	{
		SSrmClock rta, igt;
		volatile double wall_sum = 0.0;
		for (int i = 0; i < 3000; ++i) {
			const double w = random_wall(0.001, 0.2);
			wall_sum = wall_sum + w;
			srm_credit(rta, igt, make_stretch(w, 10, true, false), true);
		}
		check(igt.tick_ms == 30000 && rta.tick_ms == 0, "3000 ticks of 10 ms: tick_ms == 30000 on IGT, 0 on RTA");
		check(igt.wall_seconds == 0.0, "3000 ticks: IGT wall_seconds == 0.0");
		check(same_double(rta.wall_seconds, wall_sum), "3000 ticks: RTA is the sum of the stretch wall times, not the ticks");
		check(floor(igt.seconds() * 1000.0 + 1e-6) == 30000.0, "3000 ticks: IGT floor(seconds() * 1000 + 1e-6) == 30000");
	}

	// 3. Load: real time, never in-game time, after a play frame and after a tick.
	{
		const uint32_t prev_list[] = { 0, 10 };
		for (int i = 0; i < 2; ++i) {
			SSrmClock rta, igt;
			rta.wall_seconds = 1.0; rta.tick_ms = 500;
			igt.wall_seconds = 0.75; igt.tick_ms = 400;
			srm_credit(rta, igt, make_stretch(12.5, prev_list[i], prev_list[i] != 0, true), true);
			sprintf(buf, "load 12.5 s, gate open, prev_tick_ms %u: IGT unchanged", prev_list[i]);
			check(igt.wall_seconds == 0.75 && igt.tick_ms == 400, buf);
			sprintf(buf, "load 12.5 s, gate open, prev_tick_ms %u: RTA wall +12.5, RTA ticks unchanged", prev_list[i]);
			check(rta.wall_seconds == 13.5 && rta.tick_ms == 500, buf);
		}
	}

	// 4. Switches: the three sequences of section 3.2. The wall times are binary fractions, so sums are exact.
	{
		// play, play, tick, tick, play, play (after a play frame): IGT gets wall, wall, wall, tick, tick, wall.
		const SFrame seq[] = {
			{ ePlay, false, 0.015625 }, { ePlay, false, 0.03125 }, { eTick, false, 0.0625 },
			{ eTick, false, 0.125 }, { ePlay, false, 0.25 }, { ePlay, false, 0.5 },
		};
		SSrmClock rta, igt;
		run_sequence(ePlay, seq, 6, rta, igt);
		const double wall = 0.015625 + 0.03125 + 0.0625 + 0.5;
		check(igt.wall_seconds == wall && igt.tick_ms == 20, "switch play/tick/play: IGT wall of 4 stretches, 2 ticks");
		check(rta.wall_seconds == 0.984375 && rta.tick_ms == 0, "switch play/tick/play: RTA wall of all 6 stretches, no ticks");
	}
	{
		// tick, tick, pause, pause, tick, tick (after a tick): IGT gets tick, tick, tick, nothing, nothing, tick.
		const SFrame seq[] = {
			{ eTick, false, 0.015625 }, { eTick, false, 0.03125 }, { ePause, false, 0.0625 },
			{ ePause, false, 0.125 }, { eTick, false, 0.25 }, { eTick, false, 0.5 },
		};
		SSrmClock rta, igt;
		run_sequence(eTick, seq, 6, rta, igt);
		check(igt.wall_seconds == 0.0 && igt.tick_ms == 40, "switch tick/pause/tick: IGT 4 ticks, nothing for the pause");
		check(rta.wall_seconds == 0.984375 && rta.tick_ms == 0, "switch tick/pause/tick: RTA the wall of all 6 stretches, no ticks");
	}
	{
		// frame, load, P (tick 1), tick 2 (after a play frame): IGT gets wall, nothing, tick.
		const SFrame seq[] = {
			{ ePlay, false, 0.015625 }, { eTick, true, 12.5 }, { eTick, false, 0.25 },
		};
		SSrmClock rta, igt;
		run_sequence(ePlay, seq, 3, rta, igt);
		check(igt.wall_seconds == 0.015625 && igt.tick_ms == 10, "switch frame/load/P/tick 2: IGT wall, nothing, one tick");
		check(rta.wall_seconds == 0.015625 + 12.5 + 0.25 && rta.tick_ms == 0, "switch frame/load/P/tick 2: RTA wall of all 3 stretches, the load included, no ticks");
	}

	// 5. Pause outside lockstep: the play rule, wall time to both clocks.
	{
		SSrmClock rta, igt;
		srm_credit(rta, igt, make_stretch(0.5, 0, false, false), true);
		check(rta.wall_seconds == 0.5 && igt.wall_seconds == 0.5 && rta.tick_ms == 0 && igt.tick_ms == 0,
			"pause outside lockstep: wall time to RTA and IGT");
	}

	// 6. Longer ticks: 20 and 40 ms.
	{
		const uint32_t tick_list[] = { 20, 40 };
		for (int t = 0; t < 2; ++t) {
			SSrmClock rta, igt;
			volatile double wall_sum = 0.0;
			for (int i = 0; i < 1000; ++i) {
				const double w = random_wall(0.001, 0.2);
				wall_sum = wall_sum + w;
				srm_credit(rta, igt, make_stretch(w, tick_list[t], true, false), true);
			}
			const uint64_t expect = uint64_t(tick_list[t]) * 1000u;
			sprintf(buf, "1000 ticks of %u ms: IGT tick_ms == %u, no wall; RTA the wall sum, no ticks", tick_list[t], (unsigned)expect);
			check(igt.tick_ms == expect && igt.wall_seconds == 0.0 && rta.tick_ms == 0 && same_double(rta.wall_seconds, wall_sum), buf);
			sprintf(buf, "1000 ticks of %u ms: floor(seconds() * 1000 + 1e-6) == %u", tick_list[t], (unsigned)expect);
			check(floor(igt.seconds() * 1000.0 + 1e-6) == double(expect), buf);
		}
	}

	// 7. Gate closed on a tick stretch: RTA gets the wall time, IGT nothing.
	{
		SSrmClock rta, igt;
		srm_credit(rta, igt, make_stretch(0.08, 10, true, false), false);
		check(rta.tick_ms == 0 && rta.wall_seconds == 0.08, "gate closed on a tick: RTA +wall, no tick");
		check(igt.tick_ms == 0 && igt.wall_seconds == 0.0, "gate closed on a tick: IGT nothing");
	}

	// From here on the x87 runs at 24-bit precision, as in the engine (FPU::m24r).
	_controlfp(_PC_24, _MCW_PC);
	const uint32_t factors[] = { 100, 1000, 10000 };

	// 8. Sensitivity: the naive path c.seconds() shows tick_ms 8030 one unit low at 3 decimals.
	{
		volatile uint64_t tick = 8030;
		SSrmClock c;
		c.tick_ms = tick;
		const uint64_t units = hud_units(c.seconds(), 1000);
		if (units == 8030)
			check(false, "naive path gives 8030 for tick_ms 8030: not built with /arch:IA32");
		else
			check(units == 8029, "naive path at 24 bits gives 8029 for tick_ms 8030 (the defect is visible)");
	}

	// 9. srm_seconds is exact on the display for every tick of 10 ms up to one hour, at 2, 3 and 4 decimals.
	{
		bool exact = true;
		uint64_t first_bad = 0;
		uint32_t bad_factor = 0;
		for (uint64_t t = 10; t <= 3600000 && exact; t += 10) {
			SSrmClock c;
			c.tick_ms = t;
			const double s = srm_seconds(c);
			for (int f = 0; f < 3; ++f) {
				if (hud_units(s, factors[f]) != t * factors[f] / 1000) {
					exact = false;
					first_bad = t;
					bad_factor = factors[f];
					break;
				}
			}
		}
		if (exact)
			sprintf(buf, "srm_seconds at 24 bits: every tick 10..3600000 ms exact at factors 100, 1000, 10000");
		else
			sprintf(buf, "srm_seconds at 24 bits: tick_ms %u wrong at factor %u", (unsigned)first_bad, bad_factor);
		check(exact, buf);
	}

	// 10. Differences of two tick times (Map, split rows) are exact with srm_difference.
	{
		bool exact = true;
		for (int i = 0; i < 5000 && exact; ++i) {
			uint64_t a = uint64_t(next_u32() % 360000u + 1u) * 10u;
			uint64_t b = uint64_t(next_u32() % 360000u + 1u) * 10u;
			if (a < b) { const uint64_t x = a; a = b; b = x; }
			SSrmClock ca, cb;
			ca.tick_ms = a;
			cb.tick_ms = b;
			const double d = srm_difference(srm_seconds(ca), srm_seconds(cb), true);
			for (int f = 0; f < 3; ++f)
				if (hud_units(d, factors[f]) != (a - b) * factors[f] / 1000)
					exact = false;
		}
		check(exact, "srm_difference at 24 bits: 5000 pairs of tick times exact at factors 100, 1000, 10000");
	}

	// 11. Play: a clock without ticks reads its wall time bit for bit, and the play identity holds at 24 bits.
	{
		bool same = true;
		for (int i = 0; i < 1000; ++i) {
			SSrmClock c;
			c.wall_seconds = random_wall(0.0, 4000.0);
			if (!same_double(srm_seconds(c), c.wall_seconds))
				same = false;
		}
		check(same, "srm_seconds of a clock without ticks is its wall_seconds bit for bit");

		SSrmClock rta, igt;
		volatile double old_rta = 0.0, old_igt = 0.0;
		same = true;
		for (int i = 0; i < 10000; ++i) {
			const double wall = random_wall(0.0, 0.25);
			const bool open = (next_u32() & 1u) != 0;
			old_rta = old_rta + wall;
			if (open) old_igt = old_igt + wall;
			srm_credit(rta, igt, make_stretch(wall, 0, false, false), open);
			if (!same_double(rta.wall_seconds, old_rta) || !same_double(igt.wall_seconds, old_igt) ||
				!same_double(srm_seconds(rta), old_rta) || !same_double(srm_seconds(igt), old_igt))
				same = false;
		}
		check(same, "play identity at 24 bits: 10000 random stretches give the old two doubles bit for bit");
		check(!same_double(srm_difference(1.0, 1.0 / 3.0, false), 0.0), "srm_difference without precision computes a - b");
	}

	// 12. The precision is 24 bits again after srm_seconds and after an SSrmPrecise scope.
	{
		SSrmClock c;
		c.tick_ms = 8030;
		(void)srm_seconds(c);
		check((_controlfp(0, 0) & _MCW_PC) == _PC_24, "precision is 24 bits after srm_seconds");
		{
			SSrmPrecise precise;
			check((_controlfp(0, 0) & _MCW_PC) == _PC_53, "precision is 53 bits inside an SSrmPrecise scope");
		}
		check((_controlfp(0, 0) & _MCW_PC) == _PC_24, "precision is 24 bits after an SSrmPrecise scope");
		{
			SSrmPrecise off(false);
			check((_controlfp(0, 0) & _MCW_PC) == _PC_24, "SSrmPrecise(false) leaves the precision alone");
		}

		// The scope changes only the precision: the whole control word and MXCSR are as before.
		const unsigned int cw_before = _controlfp(0, 0);
		const unsigned int csr_before = _mm_getcsr();
		{
			SSrmPrecise precise;
		}
		check(_controlfp(0, 0) == cw_before && _mm_getcsr() == csr_before,
			"the whole control word and MXCSR are unchanged after an SSrmPrecise scope");
		(void)srm_seconds(c);
		check(_controlfp(0, 0) == cw_before && _mm_getcsr() == csr_before,
			"the whole control word and MXCSR are unchanged after srm_seconds");
		(void)srm_difference(1.0, 0.25, true);
		check(_controlfp(0, 0) == cw_before && _mm_getcsr() == csr_before,
			"the whole control word and MXCSR are unchanged after srm_difference");
	}

	// 13. The reference times of the splits table (gamedata/speedrun/timer.ltx), at 24 bits ambient precision.
	// parse_reference_replica is a replica of try_parse_time_value's arithmetic (SpeedrunTimer.cpp) and
	// hud_units of format_time_value's and format_delta_value's truncation; the engine functions are not
	// linked into this test.
	{
		const char* texts[] = { "1:36.200", "1:02.600", "0:53.800", "0:59.600", "1:18.800", "1:24.200", "1:14.900", "0:20.300" };
		const uint64_t ref_ms[] = { 96200, 62600, 53800, 59600, 78800, 84200, 74900, 20300 };
		const int count = 8;

		// a. Parsed at 24 bits and shown at 24 bits: each row reads its own text at 3 decimals (the old path of a run without ticks; the display now reads the 53-bit parse at 53 bits, case c).
		bool ok = true;
		for (int i = 0; i < count; ++i)
			if (hud_units(parse_reference_replica(texts[i]), 1000) != ref_ms[i])
				ok = false;
		check(ok, "references parsed and shown at 24 bits read their text at 3 decimals");

		// b. Parsed at 24 bits and shown at 53 bits: at least one row reads one unit low (the defect).
		int low = 0;
		for (int i = 0; i < count; ++i) {
			const double ref = parse_reference_replica(texts[i]);
			SSrmPrecise precise;
			if (hud_units(ref, 1000) + 1 == ref_ms[i])
				++low;
		}
		sprintf(buf, "references parsed at 24 bits and shown at 53 bits: %d of 8 rows read one unit low (the defect is visible)", low);
		check(low > 0, buf);

		// c. Parsed at 53 bits and shown at 53 bits: every row reads its text at 2, 3 and 4 decimals.
		double precise_ref[8];
		ok = true;
		for (int i = 0; i < count; ++i) {
			SSrmPrecise precise;
			precise_ref[i] = parse_reference_replica(texts[i]);
			for (int f = 0; f < 3; ++f)
				if (hud_units(precise_ref[i], factors[f]) != ref_ms[i] * factors[f] / 1000)
					ok = false;
		}
		check(ok, "references parsed and shown at 53 bits read their text at 2, 3 and 4 decimals");

		// d. A tick time minus a reference on a millisecond boundary gives the exact delta, both signs
		// (95.700 against 1:36.200 is 500 units at 3 decimals, and so is 96.700).
		const int64_t offsets[] = { -1234, -500, -1, 1, 500, 1234 };
		ok = true;
		for (int i = 0; i < count; ++i) {
			for (int o = 0; o < 6; ++o) {
				SSrmClock c;
				c.tick_ms = uint64_t(int64_t(ref_ms[i]) + offsets[o]);
				SSrmPrecise precise;
				const double delta = srm_difference(srm_seconds(c), precise_ref[i], true);
				const bool sign_ok = (offsets[o] < 0) ? (delta < 0.0) : (delta > 0.0);
				const double magnitude = fabs(delta);
				const uint64_t want = uint64_t(offsets[o] < 0 ? -offsets[o] : offsets[o]);
				for (int f = 0; f < 3; ++f)
					if (!sign_ok || hud_units(magnitude, factors[f]) != want * factors[f] / 1000)
						ok = false;
			}
		}
		check(ok, "tick time minus reference: exact delta units at 2, 3 and 4 decimals, both signs (8 rows, 6 offsets)");
	}

	// 14. The hand hard reload (srm_hr_*), at 24-bit x87 like the engine, with a 3600 s base in the first group.
	run_hand_reload_tests();

	// 15. Live RTA for the panel (srm_live_rta_seconds): the edge cases at 24 bits like the engine; the shown-equals-credit loop at 53 bits, as Render and OnFrame now compute it.
	{
		const uint64_t freq = 10000000u;
		check(srm_live_rta_seconds(false, 100, 200, freq) == 0.0, "live RTA: not counting is 0");
		check(srm_live_rta_seconds(true, 0, 200, freq) == 0.0, "live RTA: no previous QPC is 0");
		check(srm_live_rta_seconds(true, 100, 200, 0) == 0.0, "live RTA: no QPC frequency is 0");
		check(srm_live_rta_seconds(true, 200, 200, freq) == 0.0, "live RTA: now == last is 0");
		check(srm_live_rta_seconds(true, 300, 200, freq) == 0.0, "live RTA: now < last is 0");
		check(srm_live_rta_seconds(true, 100, 5000100, freq) == 0.5, "live RTA: the wall time since the last sample");

		// The shown value (wall + live, built at 53 bits like the credit, as Render does) is what srm_credit stores next.
		SSrmPrecise precise(true);
		bool equal = true, monotonic = true;
		const uint64_t tick_list[] = { 0, 12340 };
		// (gap, prev_tick_ms) pairs: no gap, a gap, a lockstep tick pending, and a gap with a tick pending.
		// RTA gets the wall time in all of them.
		const int gap_list[4] = { 0, 1, 0, 1 };
		const uint32_t prev_list[4] = { 0, 0, 10, 10 };
		for (int k = 0; k < 2; ++k) {
			for (int gi = 0; gi < 4; ++gi) {
				const int gap = gap_list[gi];
				const uint32_t prev_ms = prev_list[gi];
				SSrmClock base;
				base.wall_seconds = 1234.5678;
				base.tick_ms = tick_list[k];
				const uint64_t last = 1000;
				double prev_shown = 0.0;
				for (uint64_t now = last + 1; now < last + 400000000u; now += 7919317u) {
					const double live = srm_live_rta_seconds(true, last, now, freq);
					SSrmClock shown = base;
					volatile double w = base.wall_seconds + live;
					shown.wall_seconds = w;
					SSrmClock rta = base, igt;
					srm_credit(rta, igt, make_stretch(double(now - last) / double(freq), prev_ms, k != 0, gap != 0), true);
					const double s_shown = srm_seconds(shown);
					if (s_shown != srm_seconds(rta))
						equal = false;
					if (s_shown < prev_shown)
						monotonic = false;
					prev_shown = s_shown;
				}
			}
		}
		check(equal, "live RTA: shown value equals srm_seconds after srm_credit of the same stretch (wall, tick-bearing, load gap)");
		check(monotonic, "live RTA: shown value never steps back as time passes");
	}

	// 15b. Long-run drift: 1,000,000 stretches of 7.0001 ms (70001 counts at 10 MHz, ~2 h). The timer computes the
	// stretch and the sums at 53 bits (OnFrame); the same loop at the engine's 24 bits drifts by seconds.
	{
		const uint64_t freq = 10000000u;
		const uint64_t delta = 70001u;
		const int frames = 1000000;
		const uint64_t total = delta * uint64_t(frames);
		double exact = 0;	// 7000.1 s from the integer sum, computed at 53 bits
		{
			SSrmPrecise precise(true);
			volatile double ex = double(total) / double(freq);
			exact = ex;
		}
		double err_rta_on = 0, err_igt_on = 0, err_raw_on = 0, err_rta_off = 0, err_igt_off = 0;
		{
			SSrmPrecise precise(true);
			SSrmClock rta, igt, raw;
			for (int i = 0; i < frames; ++i) {
				volatile double wall = double(delta) / double(freq);
				const SSrmStretch st = make_stretch(wall, 0, false, false);
				srm_credit(rta, igt, st, true);
				srm_credit_raw(raw, st, true);
			}
			volatile double e = srm_seconds(rta) - exact;
			err_rta_on = fabs(e);
			e = srm_seconds(igt) - exact;
			err_igt_on = fabs(e);
			e = srm_seconds(raw) - exact;
			err_raw_on = fabs(e);
		}
		{
			// No scope: the engine's 24-bit state.
			SSrmClock rta, igt;
			for (int i = 0; i < frames; ++i) {
				volatile double wall = double(delta) / double(freq);
				srm_credit(rta, igt, make_stretch(wall, 0, false, false), true);
			}
			err_rta_off = fabs(srm_seconds(rta) - exact);
			err_igt_off = fabs(srm_seconds(igt) - exact);
		}
		printf("drift over %d frames of %.4f ms (%.1f s): 53-bit scope rta %.9f s, igt %.9f s, raw %.9f s;"
			" 24-bit without scope rta %.6f s, igt %.6f s\n",
			frames, double(delta) * 1000.0 / double(freq), exact, err_rta_on, err_igt_on, err_raw_on, err_rta_off, err_igt_off);
		check(err_rta_on < 1e-6, "drift: RTA inside the 53-bit scope stays within 1 us over 1,000,000 stretches");
		check(err_igt_on < 1e-6, "drift: IGT inside the 53-bit scope stays within 1 us over 1,000,000 stretches");
		check(err_raw_on < 1e-6, "drift: srm_credit_raw inside the 53-bit scope stays within 1 us over 1,000,000 stretches");
		check(err_rta_off > 0.1 && err_igt_off > 0.1, "drift: the same loop at 24 bits without the scope drifts by more than 100 ms");
	}

	// 16. Row colours (srm_row_idle).
	check(srm_row_idle(false, 0.0), "row idle: stopped at 0");
	check(!srm_row_idle(true, 0.0), "row active: running at 0 (a load)");
	check(!srm_row_idle(false, 1.5), "row active: stopped with a value");
	check(!srm_row_idle(true, 2.0), "row active: running with a value");

	// 17. Panel counting (srm_panel_counting): running, or armed inside a load title that starts the run; never suspended or finished.
	check(srm_panel_counting(true, false, false, false, false), "panel counting: running");
	check(srm_panel_counting(false, true, true, false, false), "panel counting: armed with a load title");
	check(!srm_panel_counting(false, true, false, false, false), "panel counting: armed without a load title is not");
	check(!srm_panel_counting(false, false, true, false, false), "panel counting: not armed with a load title is not");
	check(!srm_panel_counting(true, false, false, true, false), "panel counting: suspended is not");
	check(!srm_panel_counting(false, true, true, true, false), "panel counting: armed and suspended is not");
	check(!srm_panel_counting(true, false, false, false, true), "panel counting: finished is not");

	// 18. The Pripyat exit cube (srm_pri_exit_box_contains).
	{
		const float cx = SRM_PRI_EXIT_X, cy = SRM_PRI_EXIT_Y, cz = SRM_PRI_EXIT_Z;
		// c + 0.75f is not always a float whose distance to c rounds back to 0.75f (y = -0.683 - 0.75 lands past the face);
		// the face is then the nearest float toward the centre.
		struct F { static float face(float c, float d) { float v = c + d; if (fabsf(v - c) > 0.75f) v = nextafterf(v, c); return v; } };
		const float xp = F::face(cx, 0.75f), xm = F::face(cx, -0.75f), yp = F::face(cy, 0.75f), ym = F::face(cy, -0.75f), zp = F::face(cz, 0.75f), zm = F::face(cz, -0.75f);
		check(srm_pri_exit_box_contains(cx, cy, cz), "pri box: the centre is inside");
		check(srm_pri_exit_box_contains(33.459f, -0.683f, 463.038f), "pri box: the design's coordinates are inside");
		bool corners_in = true;
		for (int i = 0; i < 8; ++i)
			corners_in = corners_in && srm_pri_exit_box_contains((i & 1) ? xp : xm, (i & 2) ? yp : ym, (i & 4) ? zp : zm);
		check(corners_in, "pri box: all 8 corners (+/- 0.75) are inside");
		bool corners_out = true;
		for (int i = 0; i < 8; ++i)
			corners_out = corners_out && !srm_pri_exit_box_contains(cx + ((i & 1) ? 0.751f : -0.751f), cy + ((i & 2) ? 0.751f : -0.751f), cz + ((i & 4) ? 0.751f : -0.751f));
		check(corners_out, "pri box: all 8 corners at 0.751 are outside");
		check(srm_pri_exit_box_contains(xp, cy, cz) && srm_pri_exit_box_contains(xm, cy, cz), "pri box: x faces at 0.75 are inside");
		check(srm_pri_exit_box_contains(cx, yp, cz) && srm_pri_exit_box_contains(cx, ym, cz), "pri box: y faces at 0.75 are inside");
		check(srm_pri_exit_box_contains(cx, cy, zp) && srm_pri_exit_box_contains(cx, cy, zm), "pri box: z faces at 0.75 are inside");
		check(!srm_pri_exit_box_contains(cx + 0.751f, cy, cz) && !srm_pri_exit_box_contains(cx - 0.751f, cy, cz), "pri box: x at 0.751 is outside");
		check(!srm_pri_exit_box_contains(cx, cy + 0.751f, cz) && !srm_pri_exit_box_contains(cx, cy - 0.751f, cz), "pri box: y at 0.751 is outside");
		check(!srm_pri_exit_box_contains(cx, cy, cz + 0.751f) && !srm_pri_exit_box_contains(cx, cy, cz - 0.751f), "pri box: z at 0.751 is outside");
		check(!srm_pri_exit_box_contains(0.0f, 0.0f, 0.0f) && !srm_pri_exit_box_contains(33.459f, -0.683f, 0.0f), "pri box: far points are outside");
		check(!srm_pri_exit_box_contains(cx + 10.0f, cy + 10.0f, cz + 10.0f), "pri box: a point 10 m off on every axis is outside");
	}

	// 19. The Pripyat exit hold latch (srm_pri_exit_hold_step): args are hold, ready, on_pripyat, in_box, suspended.
	{
		bool hold = false;
		check(srm_pri_exit_hold_step(hold, true, true, true, false) == eSrmPriExitOn && hold, "pri hold: sets on Pripyat, ready, in the cube, not suspended");
		check(srm_pri_exit_hold_step(hold, true, true, false, false) == eSrmPriExitNone && hold, "pri hold: stays after the actor leaves the cube");
		check(srm_pri_exit_hold_step(hold, true, true, true, true) == eSrmPriExitNone && hold, "pri hold: stays while suspended (no drop)");
		check(srm_pri_exit_hold_step(hold, false, true, true, false) == eSrmPriExitOffUnloaded && !hold, "pri hold: drops on a frame with no ready level");
		hold = false;
		srm_pri_exit_hold_step(hold, true, true, true, false);
		check(srm_pri_exit_hold_step(hold, true, false, true, false) == eSrmPriExitOffLevel && !hold, "pri hold: drops on another level");
		hold = true;
		check(srm_pri_exit_hold_step(hold, false, false, false, true) == eSrmPriExitOffUnloaded && !hold, "pri hold: drops while suspended, no ready level");
		hold = true;
		check(srm_pri_exit_hold_step(hold, true, false, false, true) == eSrmPriExitOffLevel && !hold, "pri hold: drops while suspended, another level");
		hold = false;
		check(srm_pri_exit_hold_step(hold, true, true, true, true) == eSrmPriExitNone && !hold, "pri hold: no set while suspended");
		check(srm_pri_exit_hold_step(hold, false, true, true, false) == eSrmPriExitNone && !hold, "pri hold: no set without a ready level");
		check(srm_pri_exit_hold_step(hold, true, false, true, false) == eSrmPriExitNone && !hold, "pri hold: no set on another level");
		check(srm_pri_exit_hold_step(hold, true, true, false, false) == eSrmPriExitNone && !hold, "pri hold: no set outside the cube");
		hold = true;
		check(srm_pri_exit_hold_step(hold, false, false, true, false) == eSrmPriExitOffUnloaded && !hold, "pri hold: not ready wins over another level");
		check(srm_pri_exit_hold_step(hold, true, true, true, false) == eSrmPriExitOn && hold, "pri hold: sets again on the next frame after a drop");
		check(!strcmp(srm_pri_exit_event_why(eSrmPriExitOn), "box") && !strcmp(srm_pri_exit_event_why(eSrmPriExitOffUnloaded), "unloaded") && !strcmp(srm_pri_exit_event_why(eSrmPriExitOffLevel), "level"), "pri hold: event names");
	}

	// 20. The zero of a run for the srm demo recorder: RTA equals the QPC stretch since it at every timer frame.
	{
		const uint64_t freq = 10000000, reset = 5000000000ull;
		const uint64_t load = 39393670, frame = 12571;		// the load of the take of playtest w2-lanec-r2, then 800 fps
		uint64_t last = reset, now = reset + load;
		const uint64_t zero = srm_run_zero_qpc(last, now, freq);
		SSrmClock rta, igt;
		bool same = true;
		for (int i = 0; i < 5000; ++i) {
			SSrmPrecise precise;
			volatile double wall = double(now - last) / double(freq);
			srm_credit(rta, igt, make_stretch(wall, 0, false, i == 0), true);
			const double real = double(now - zero) / double(freq);
			if (fabs(rta.wall_seconds - real) > 1e-6)
				same = false;
			last = now;
			now += frame;
		}
		check(zero == reset, "run zero: the start of the stretch that the start frame credits");
		check(same, "run zero: RTA is the QPC stretch since the zero in every frame behind a load of 3.9 s");
		check(srm_run_zero_qpc(0, 777, freq) == 777 && srm_run_zero_qpc(5, 777, 0) == 777, "run zero: without a credited stretch it is the start itself");
	}

	if (!g_fail)
		printf("all ok\n");
	return g_fail;
}
