#pragma once

// The checkpoints of the editing session (spec 7.5, 17.3, amendments K6, K7, K10, K12, K13, K14, W5):
// savestates of the actor that the session keeps while it simulates and restores instead of loading
// the save again, for a seek and for the re-simulation after a text change. Every use is checked
// against recorded data: the samples a restored run passes before the tick it must be correct from,
// and the state at every checkpoint it passes. A difference drops all checkpoints and carries the
// request out by reload; a second one in the same session switches checkpoints off. The code is in
// TasEdCheckpoints.cpp (members of CSession), the editor's self-test in TasEdSelftest.cpp.

#include "TasEdSavestate.h"
#include "core/TasEdCheckpointPolicy.h"

namespace tased {

// One checkpoint: the state at a tick boundary (ticks 0 to tick-1 have run) and the session's own
// bookkeeping of the run at that boundary, which the state does not hold.
struct SCheckpoint {
	u32				tick;
	SStateBlob		blob;
	u32				wait_since, wait_ip, rest_ticks;
	int				wait_kind;
	bool			program_running;
	bool			interaction;					// captured by an interaction's unchecked run (a preview window and the run on from it):
													// dropped before the interaction's checked run (CkDropInteraction)
	u32				epoch;							// the frozen world's epoch at the capture (plan 2026-12-03-tas-loot-live-vs-true A3a,
													// TasFrozenEpoch): a restore follows the epoch rule (EpochRestoreDecision)
};

enum ECkRun { eCkRunNone = 0, eCkRunSeek, eCkRunText, eCkRunPreview, eCkRunSelftest };

struct SCheckpoints {
	std::vector<SCheckpoint*>	list;				// ascending ticks
	u32				bytes;							// blob bytes of all of them
	bool			enabled;						// FALSE after the second mismatch of the session (spec K13)
	u32				mismatches;
	bool			capture_due;					// a capture was due on a boundary at which none was possible
	bool			refusal_logged;					// the reason StateCanCapture gave was logged since the last capture, restore or boot
	u32				capture_force;					// a boundary at which a capture is taken in any case (the anchor of an interaction), u32(-1)
	SCheckpoint*	fresh;							// captured on this boundary before CheckHorizon updated the wait bookkeeping
	bool			first_run;						// the first run of the session is under way: afterwards the actor returns to tick 0 (spec K14)
	bool			first_boot_captured;			// the run under way is the session's first boot's: its first captures are kept (first_boot)
	std::vector<u32>		first_boot_ticks;	// the first captures of the session's first boot, kept for the self-test's E1 and E1b: the
	std::vector<SStateBlob>	first_boot;			// return to tick 0 after the first run reloads in the early start mode and drops the list

	// The run that started from a restore.
	ECkRun			run;
	u32				run_from;						// the tick restored
	u32				check_until;					// samples before this tick are recorded data the run is checked against
	bool			checked;						// FALSE in a preview window: no overlap check
	u32				seek_tick;						// a seek: its target
	u32				return_to;						// after the horizon: the session seeks here, u32(-1) when not; noted only while
													// CSession::m_text_return is u32(-1), and that one only while this is (Task 18 of plan 2)
	bool			mismatch_due;					// a difference was found inside a tick: the fallback runs after it
	u32				mismatch_tick;
	string128		mismatch_field;

	// Interactive edits (spec K12).
	bool			interactive;
	bool			interacted;						// a text was applied in this interaction
	u32				interact_changed;				// the earliest changed tick of the interactions since the last re-check: an
													// interaction that begins while a re-check is due keeps it (minor 1 of the
													// whole-branch review)
	bool			recheck_due;					// the interaction ended: the last text is simulated once more, checked
	bool			preview;						// a preview window runs
	u32				preview_from;					// its changed tick
	bool			preview_landed;
	CTimer			preview_clock;

	// Every toast of the session as it was raised: the front end takes them in order (CSession::TakeToast,
	// toast_taken: how many it took; two toasts of one frame both reach it, minor 6 of the whole-branch
	// review), and the tests look at them without taking them (CSession::LookToast, toast_looked).
	std::vector<std::pair<std::string, int> >	toast_raised;
	size_t			toast_taken;
	size_t			toast_looked;

	// The editor's self-test (TasEdSelftest.cpp).
	struct SEdSelftest*		selftest;
	struct SIaSelftest*		interactive_test;
	bool			force_level_boot;				// the next boot goes by disconnect and start (self-test E1b)
	bool			fault_due;						// the test switch's delayed fault is due on this boundary (StateFaultTick)
	bool			perf_on;
	u32				perf_ticks;
	float			perf_ms;
	CTimer			perf_clock;

	// Rulings R3 and R4 (fix round 2): a sample of a restored world that differed beyond the checked
	// stretch, and the reload that decides who was wrong.
	bool			suspect_due;					// the fallback runs on this boundary (CkSuspectFallback)
	bool			suspect_boot;					// the next boot is the fallback's reload: it keeps the decision
	u32				suspect_tick;					// the tick that differed, while undecided; u32(-1) when none
	string128		suspect_field;
	u32				suspect_target;					// what was asked for: the target of the reload, u32(-1) the horizon
	bool			suspect_play;					// play goes on from the target after the reload
	float			suspect_speed;
	bool			suspect_extend;					// the growth of a work range goes on past the target

	// One faulty prediction is counted once (minor 11 of the whole-branch review): a mismatch of K13 counted
	// at a recorded sample that a restored world predicted (kSampleFlagFromRestore) blames that prediction;
	// the reload of its fallback that then contradicts the same samples (R5) counts nothing. The tick of
	// that count, u32(-1) when none; cleared by the next restore (a new prediction) and by the R5 it covers.
	u32				counted_prediction;

	// The epoch rule (plan 2026-12-03-tas-loot-live-vs-true A3a): the reboots it took in this session (each logged).
	u32				epoch_reboots;

	SCheckpoints();
};

// The epoch rule (plan 2026-12-03-tas-loot-live-vs-true A3a) for a restore of checkpoint picked (an index into ck.list, -1
// none) in the world as it stands (TasFrozenEpoch): EpochRestoreDecision over the checkpoints' epochs. TasEdCheckpoints.cpp.
SEpochDecision	CkEpochDecision(const SCheckpoints& ck, int picked);

}
