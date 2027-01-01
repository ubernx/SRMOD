#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdCheckpoints.h"
#include "TasEdWorld.h"
#include "core/TasEdCheckpointPolicy.h"
#include "../../TASLevelChange.h"
#include "../TasFrozenWindows.h"

bool TasLootMirrorOpen();                   // UIGameSP.cpp

// The checkpoints of the session (spec 7.5, 17.3, amendments K6, K7, K10, K12, K13, K14, W5).
//
// While the world is frozen a checkpoint is stored every tas_editor_checkpoint_ticks ticks and on every
// tick on which a wait resolved, when StateCanCapture allows (otherwise on the next boundary that does);
// the capture at the autostart point is checkpoint 0. Every boot drops all of them, so after a live run
// and after any reload the next frozen run builds them again.
//
// A seek to T restores the checkpoint PickCheckpoint names for T and runs to T; a seek to 0 restores
// checkpoint 0 and arms the program's start (in the early start mode tick 0 has no checkpoint and is
// reached by reload). A text change finds the tick from which the new text acts (ChangedTick), drops
// the checkpoints after it, restores the one PickCheckpoint names for it, swaps the program in and runs
// to the horizon; afterwards the actor returns to the tick the playhead had, at once where a checkpoint
// restores that tick, and lazily where only a reload reaches it (the early start mode's tick 0): the
// world then stays where the run ended until something needs it at the playhead. Every sample such a run
// records before the tick it must be correct from is compared with the recorded one, and at every
// checkpoint it passes the state is compared with the stored one (StateEqual). A difference:
//   [tas_editor] checkpoint mismatch at tick <n> field <f>[: checkpoints are off for this session]
// all checkpoints are dropped and the request is carried out by reload, which records new ones.
//
// A restored world never overrules a recorded path (fix round 2, rulings R1 to R5). The world descends
// from a restore from the restore on until the next boot (R1, StateRestoredSinceLoad). A sample pushed
// in such a world carries kSampleFlagFromRestore (R2). A compare run of such a world that differs from a
// recorded sample beyond the checked stretch pushes nothing and replaces nothing: the restore is
// suspected, all checkpoints are dropped, and the request is carried out by a reload with the text
// unchanged and the comparison on (R3). That reload decides: when it reproduces the recorded samples up
// to and including the remembered tick, the restore was wrong, a mismatch of K13 (R4); when it differs at
// or before that tick, the rules of a re-run that differs apply. A reload that differs from a sample that
// carries the bit replaces it as a re-run difference does, but counts as a mismatch of K13 (R5); a reload
// that finds such a sample equal clears its bit (fix round 4, CkVouch). In a compare run the finish and the
// token ticks of a tick are provisional until its sample is accepted: a refused sample leaves the recorded
// path's (fix round 4, HoldDispatch in TasEdSession.cpp).
//
// Memory: a checkpoint is a savestate blob of about 5.5 KB on the test base save (Task 11's round trip:
// 5476 bytes at the start point, at most 5657). The frozen world's simulated shells add to it (design
// 2026-11-27-tas-physics-prediction, 5): their baselines and resting states live once per load in the pool
// of TasEdSavestatePhysObjects.cpp and a checkpoint holds references (fix wave B, ruling R18). Measured
// 2026-11-28: the Bar (tas_test_bar, 32 shells joined) about 18 KB (levelchange_seek: count=299
// bytes=5373713; 220 KB before the pool), garmain10 (6 shells) about 7 KB (frozen_physics: count=712
// bytes=5114414; 30 KB before). The blobs together are bounded by c_bytes_max; above it
// every second checkpoint of the older ones is dropped, never checkpoint 0 and never the two nearest to
// the playhead.

int g_tas_editor_checkpoint_ticks = 25;     // tas_editor_checkpoint_ticks <5..500>: a preference, saved in the configuration

namespace tased {

namespace {
	const char* const	c_log_prefix		= "[tas_editor]";
	const u32			c_bytes_max			= 48 * 1024 * 1024;	// all checkpoint blobs of a session together
	const float			c_slice_ms			= 6.f;				// real time of one frame's batch of ticks
	const float			c_interactive_ms	= 12.f;				// the same while interactive edits run (spec K12)
	const u32			c_anchor_near		= 10;				// an interaction's anchor closer than this to its tick is used as it is
	const u32			c_preview_max		= 200;				// ticks of a preview window at most
	const u32			c_first_boot_kept	= 4;				// captures of the first boot kept for the self-test (E1, E1b)

	// A request by checkpoint ends where the same request by reload ends (minor 8 of the whole-branch
	// review): with a work-range end at limit, a run from the start stops after the sample of tick limit
	// (CheckHorizon). A run that must be correct beyond limit + 1 is therefore a run to limit + 1: its
	// restore lies at or before limit, and its new samples begin at limit + 1, where the run stops.
	u32 within_limit(u32 tick, u32 limit)
	{
		return limit != u32(-1) && tick > limit + 1 ? limit + 1 : tick;
	}

	// The epoch rule (plan 2026-12-03-tas-loot-live-vs-true A3a; core/TasEdCheckpointPolicy.h EpochRestoreDecision): the
	// strict form (every restore in a world with epoch > 0 reboots) is not built; the plan ships it only when a restore of
	// the world's own epoch is shown to differ.
	const bool			c_epoch_strict		= false;

	SEpochDecision epoch_decision(const SCheckpoints& ck, int picked)
	{
		return CkEpochDecision	(ck, picked);
	}

	// The index a restore uses after the rule: the picked one (direct), an earlier one of the world's epoch (forward), -1
	// (none, or a reboot).
	int epoch_index(const SCheckpoints& ck, int picked)
	{
		const SEpochDecision	d = epoch_decision(ck, picked);
		return d.kind == eEpochDirect || d.kind == eEpochForward ? d.index : -1;
	}
}

SEpochDecision CkEpochDecision(const SCheckpoints& ck, int picked)
{
	std::vector<unsigned>	epochs;
	for (size_t i = 0; i < ck.list.size(); ++i)
		epochs.push_back	(ck.list[i]->epoch);
	return EpochRestoreDecision	(epochs, picked, TasFrozenEpoch(), c_epoch_strict);
}

// One line per reboot the epoch rule takes (the caller then reloads the save and runs to the tick):
//   [tas_editor] epoch rule: reboot world_epoch=<n> target_epoch=<n> tick=<n> for=<seek|text|selftest> reboots=<count>
void CSession::CkEpochReboot(u32 world_epoch, u32 target_epoch, u32 tick, LPCSTR why)
{
	SCheckpoints& ck	= Ck();
	++ck.epoch_reboots;
	Msg					("%s epoch rule: reboot world_epoch=%u target_epoch=%u tick=%u for=%s reboots=%u", c_log_prefix, world_epoch, target_epoch,
						 tick, why, ck.epoch_reboots);
	FlushLog			();
}

SCheckpoints::SCheckpoints() :
	bytes(0), enabled(true), mismatches(0), capture_due(false), refusal_logged(false), capture_force(u32(-1)), fresh(0), first_run(false), first_boot_captured(false),
	run(eCkRunNone), run_from(0), check_until(0), checked(true), seek_tick(0), return_to(u32(-1)), mismatch_due(false), mismatch_tick(0),
	interactive(false), interacted(false), interact_changed(u32(-1)), recheck_due(false), preview(false), preview_from(0), preview_landed(false),
	toast_taken(0), toast_looked(0), selftest(0), interactive_test(0), force_level_boot(false), fault_due(false), perf_on(false), perf_ticks(0), perf_ms(0.f),
	suspect_due(false), suspect_boot(false), suspect_tick(u32(-1)), suspect_target(u32(-1)), suspect_play(false), suspect_speed(0.f), suspect_extend(false), counted_prediction(u32(-1)),
	epoch_reboots(0)
{
	mismatch_field[0]	= 0;
	suspect_field[0]	= 0;
}

SCheckpoints& CSession::Ck() const
{
	if (!m_ck)
		m_ck			= xr_new<SCheckpoints>();
	return *m_ck;
}

bool CSession::CheckpointsEnabled() const
{
	return Ck().enabled;
}

// tas_editor_checkpoints (a switch of the tests): off drops every checkpoint and leaves seeks and
// re-simulations to reloads, as the second mismatch does; on lets the runs capture again.
void CSession::SetCheckpointsEnabled(bool on)
{
	SCheckpoints& ck	= Ck();
	ck.enabled			= on;
	if (!on)
		CkDropFrom		(0);
}

bool CSession::ActorAtPlayhead() const
{
	if (m_state == eStatePlaying)
		return true;
	if (m_state != eStateEdit)
		return false;
	return m_cursor == m_playhead && !m_req_seek && !m_req_text && !m_req_reset && Ck().return_to == u32(-1);
}

bool CSession::TakeToast(std::string& out_text, int& out_kind)
{
	SCheckpoints& ck	= Ck();
	if (ck.toast_taken >= ck.toast_raised.size())
		return false;
	out_text			= ck.toast_raised[ck.toast_taken].first;
	out_kind			= ck.toast_raised[ck.toast_taken].second;
	++ck.toast_taken;
	return true;
}

void CSession::CkToast(LPCSTR text, int kind)
{
	SCheckpoints& ck	= Ck();
	ck.toast_raised.push_back	(std::make_pair(std::string(text), kind));
}

// The next toast raised since the last look, whether or not the front end took it (TakeToast): the shell
// takes the toasts every frame, so a test that took them would see none and hide them from the user (fix
// round 4 of Task 12, point 7).
bool CSession::LookToast(std::string& out_text, int& out_kind)
{
	SCheckpoints& ck	= Ck();
	if (ck.toast_looked >= ck.toast_raised.size())
		return false;
	out_text			= ck.toast_raised[ck.toast_looked].first;
	out_kind			= ck.toast_raised[ck.toast_looked].second;
	++ck.toast_looked;
	return true;
}

// A delayed fault of the test switch that is due ends the batch on its boundary: the next PlanFrame
// applies it (CkPlan).
float CSession::CkSliceMs() const
{
	if (Ck().fault_due || AdvFreezeDue())
		return 0.f;
	return Ck().interactive ? c_interactive_ms : c_slice_ms;
}

void CSession::LogCheckpoints() const
{
	const SCheckpoints& ck	= Ck();
	Msg					("%s checkpoints count=%u bytes=%u mismatches=%u enabled=%d", c_log_prefix, (u32)ck.list.size(), ck.bytes, ck.mismatches, ck.enabled ? 1 : 0);
	FlushLog			();
}

// A fallback of the checkpoints is due on this boundary (a refused sample of this tick): it fires before a
// foreign stop of the program on the same tick ends the run (AfterTick; minor 3 of the whole-branch review).
bool CSession::CkFallbackDue() const
{
	return m_ck && (m_ck->mismatch_due || m_ck->suspect_due);
}

bool CSession::CkPending() const
{
	if (AdvPending())
		return true;
	if (!m_ck)
		return false;
	const SCheckpoints& ck	= *m_ck;
	return ck.mismatch_due || ck.suspect_due || ck.recheck_due || ck.selftest || ck.interactive_test;
}

// A run from a restore for a text (CkResim) re-simulates from the restored tick: the token ticks after it
// were cleared (CkRebuildTokens), and the samples recorded for the text before stay until the run
// passes the changed tick (PushSample cuts them there). Until then only the samples and token ticks
// before the tick the run has reached belong to the current text. A run that stopped before that tick
// (a work-range end) keeps this answer until the next run. The cursor is the index of the sample the run
// pushes next: with the cursor at the changed tick the old sample of that tick is still there (the push
// of its index cuts it), so the answer is still the cursor; only past it the path is the run's own.
u32 CSession::CkKnownTo() const
{
	if (!m_ck || (m_ck->run != eCkRunText && m_ck->run != eCkRunPreview) || m_cursor > m_ck->check_until)
		return u32(-1);
	return m_cursor;
}

bool CSession::CkHoldText() const
{
	return m_ck && m_ck->preview && m_state == eStateSimulating;
}

bool CSession::CkForceLevelBoot()
{
	SCheckpoints& ck	= Ck();
	const bool force	= ck.force_level_boot;
	ck.force_level_boot	= false;
	return force;
}

// ---------------------------------------------------------------------------------------------
// The store.

void CSession::CkDropFrom(u32 tick)
{
	SCheckpoints& ck	= Ck();
	while (!ck.list.empty() && ck.list.back()->tick >= tick)
	{
		ck.bytes		-= (u32)ck.list.back()->blob.bytes.size();
		if (ck.fresh == ck.list.back())
			ck.fresh	= 0;
		xr_delete		(ck.list.back());
		ck.list.pop_back();
	}
	if (ck.capture_force != u32(-1) && ck.capture_force >= tick)
		ck.capture_force	= u32(-1);
}

// The checkpoints an interaction's unchecked runs captured (the anchor among them): they descend from the
// preview's restore without an overlap check, so the checked run after the interaction must neither
// restore one nor compare its state with one (spec K16: a stored state inside the checked stretch; minor 2
// of the whole-branch review). The number dropped.
u32 CSession::CkDropInteraction()
{
	SCheckpoints& ck	= Ck();
	u32 dropped			= 0;
	for (size_t i = ck.list.size(); i > 0; --i)
	{
		SCheckpoint* c	= ck.list[i - 1];
		if (!c->interaction)
			continue;
		ck.bytes		-= (u32)c->blob.bytes.size();
		if (ck.fresh == c)
			ck.fresh	= 0;
		xr_delete		(c);
		ck.list.erase	(ck.list.begin() + (i - 1));
		++dropped;
	}
	ck.capture_force	= u32(-1);
	return dropped;
}

// Everything of the checkpoints and of the self-tests belongs to one session (spec K13: "off for this
// session"): the open and every way a session ends (Shutdown: a close, quit, the level unloaded, a
// takeover that fails) drop the list and free its memory, end a self-test, and put every flag back to
// its start value, so that CkPending() is never true without a session. Shutdown never runs inside
// EdSelftestPlan, which holds a reference to its self-test: the boots and the live run it starts end a
// session only from a later frame (TakeOver, TakeOverLive).
void CSession::CkSessionReset()
{
	AdvSessionReset		();
	SelftestDrop		();
	TasFrozenEpochSet	(0);
	if (!m_ck)
		return;
	EdSelftestDrop		();
	CkDropFrom			(0);
	xr_delete			(m_ck);
}

void CSession::CkOnBoot()
{
	SCheckpoints& ck	= Ck();
	StateNewLoad		();		// the blobs of the load before are refused from now on (TasEdSavestate.h)
	CkDropFrom			(0);
	TasFrozenEpochSet	(0);	// a boot's world has run no operation of the frozen loot yet (A3a)
	ck.capture_due		= false;
	ck.refusal_logged	= false;
	ck.run				= eCkRunNone;
	ck.preview			= false;
	ck.mismatch_due		= false;
	ck.suspect_due		= false;
	// A boot that replaces the session's first run (a text during it): the captures of the run after it are
	// not the first boot's (minor 5 of the whole-branch review); the return to tick 0 still follows.
	ck.first_boot_captured	= false;
	// The reload a suspicion started decides it (R4); any other boot ends the decision, with its line.
	if (ck.suspect_boot)
		ck.suspect_boot	= false;
	else
		CkSuspicionUndecided	("another boot");
}

// R4: a decision that something else ended before the reload passed the remembered tick: nothing was
// decided, nothing is counted (minor 3 of the re-review: every such end has its line).
void CSession::CkSuspicionUndecided(LPCSTR why)
{
	SCheckpoints& ck	= Ck();
	if (ck.suspect_tick == u32(-1))
		return;
	Msg					("%s checkpoint suspicion at tick %u ends undecided: %s", c_log_prefix, ck.suspect_tick, why);
	FlushLog			();
	ck.suspect_tick		= u32(-1);
}

// R1: the world the session stands in descends from a restore (the savestate keeps it: set by every
// restore, cleared by every boot).
bool CSession::CkFromRestore() const
{
	return StateRestoredSinceLoad();
}

// R2: a sample recorded in a world that descends from a restore carries the provenance bit.
SSample CSession::CkProvenance(const SSample& sample) const
{
	SSample s			= sample;
	if (CkFromRestore())
		s.flags			|= kSampleFlagFromRestore;
	// Plan 3 Task 9: a sample of a live world (an advance before its epoch, the live prediction).
	if (!TasEdWorldFrozen())
		s.flags			|= kSampleFlagLive;
	return s;
}

// A run that does not start from a restore (a seek forward from where the world stands, play): no
// overlap check and no fallback of an earlier restored run applies to it, also when it starts in the
// frame in which that run stopped (ApplyTimeRequests runs before CkPlan).
void CSession::CkPlainRun()
{
	if (m_ck)
		m_ck->run		= eCkRunNone;
}

// At the boundary the world stands at (tick m_cursor). Stored in tick order; above the bound the older
// ones are thinned out.
void CSession::CkCapture(bool at_start_point)
{
	SCheckpoints& ck	= Ck();
	// A latched level change answer is delivered at the next frame top and is not part of a checkpoint: the
	// boundary is not captured and the capture is due again, so that a seek re-simulates from the
	// previous checkpoint (design 2026-11-24-tas-levelchange-gate, 5.5).
	// The capture is postponed under the script's pause as well (a paused device with the window active; design
	// 2026-11-25-tas-pulses-keep-prediction, 4), the same rule as StateWorldCanCapture. So is it while the loot window
	// mirror is open (design 2026-12-01-tas-corpse-use-prediction, 8): no checkpoint holds it, every restore closes it.
	// With tas_editor_predict_loot the real loot and inventory windows run in frozen ticks: no checkpoint holds one open
	// either (TasFrozenWindowOpen); the frozen cursor and the windows' state go with each checkpoint.
	if (TASLevelChangePending() || (Device.Paused() && Device.b_is_Active) || TasLootMirrorOpen() || TasFrozenWindowOpen())
	{
		ck.capture_due	= true;
		return;
	}
	SCheckpoint* c		= xr_new<SCheckpoint>();
	c->tick				= m_cursor;
	TasFrozenWindowsCkCapture	(c->tick);
	StateCapture		(c->blob, at_start_point);
	// StateCapture reserves 16 KB for a blob of about 5.5 KB: the stored copy keeps only its bytes, so that
	// ck.bytes counts the memory the store holds (M1 of the deep review).
	{
		xr_vector<u8>	exact;
		exact.assign	(c->blob.bytes.begin(), c->blob.bytes.end());
		exact.swap		(c->blob.bytes);
	}
	c->wait_since		= at_start_point ? 0 : m_wait_since;
	c->wait_ip			= at_start_point ? u32(-1) : m_wait_ip;
	c->wait_kind		= at_start_point ? -1 : m_wait_kind;
	c->rest_ticks		= at_start_point ? 0 : m_rest_ticks;
	c->program_running	= at_start_point ? true : m_program_running;
	c->interaction		= ck.run == eCkRunPreview;
	c->epoch			= TasFrozenEpoch();
	size_t at			= ck.list.size();
	while (at > 0 && ck.list[at - 1]->tick > c->tick)
		--at;
	if (at > 0 && ck.list[at - 1]->tick == c->tick)
	{
		xr_delete		(c);
		return;
	}
	ck.list.insert		(ck.list.begin() + at, c);
	if (!at_start_point)
		ck.fresh		= c;
	ck.bytes			+= (u32)c->blob.bytes.size();
	ck.capture_due		= false;
	ck.refusal_logged	= false;
	if (ck.capture_force == c->tick)
		ck.capture_force	= u32(-1);
	// Thinning (ThinCheckpoints): every second one of the checkpoints that may go, in passes until the
	// bound holds; checkpoint 0 (the first) and the two nearest to the user's playhead stay (during a run
	// m_playhead is the run's front, minor 14 of the whole-branch review).
	if (ck.bytes <= c_bytes_max)
		return;
	std::vector<unsigned>	ticks, sizes;
	for (size_t k = 0; k < ck.list.size(); ++k)
	{
		ticks.push_back		(ck.list[k]->tick);
		sizes.push_back		((unsigned)ck.list[k]->blob.bytes.size());
	}
	const std::vector<size_t>	drop = ThinCheckpoints(ticks, sizes, c_bytes_max, UserPlayhead());
	for (size_t k = drop.size(); k > 0; --k)
	{
		const size_t i		= drop[k - 1];
		ck.bytes			-= (u32)ck.list[i]->blob.bytes.size();
		if (ck.fresh == ck.list[i])
			ck.fresh		= 0;
		xr_delete			(ck.list[i]);
		ck.list.erase		(ck.list.begin() + i);
	}
}

// The autostart point of a frozen run (the first run and every reload): checkpoint 0.
void CSession::CkStartPoint(bool at_start_point)
{
	SCheckpoints& ck	= Ck();
	if (m_state == eStateFirstRun)
	{
		ck.first_run	= true;
		ck.first_boot_captured	= true;
	}
	SimRandomSeed		();
	string128			why;
	// A run whose world stays live (TasEdAdvance.cpp) has no checkpoint before its epoch.
	if (!ck.enabled || m_cursor != 0 || !TasEdWorldFrozen() || !StateCanCapture(why))
		return;
	CkCapture			(at_start_point);
}

bool CSession::CkRestore(u32 index, string128& out_error)
{
	SCheckpoints& ck	= Ck();
	const SCheckpoint& c	= *ck.list[index];
	// StateRestore drops a latched answer to the change-level box and an open mirror.
	if (!StateRestore(c.blob, out_error))
		return false;
	TasFrozenWindowsCkRestore	(c.tick);
	TasFrozenEpochSet	(c.epoch);	// equal to the world's: every caller asked the epoch rule (A3a)
	ClearItemNotes		();		// notes still pending belong to the run left behind, not to sample c of the restored world
	m_cursor			= c.tick;
	m_tick_valid		= false;
	m_wait_since		= c.wait_since;
	m_wait_ip			= c.wait_ip;
	m_wait_kind			= c.wait_kind;
	m_rest_ticks		= c.rest_ticks;
	m_program_running	= c.program_running;
	m_rerun				= false;
	m_after_difference	= false;
	m_return_to			= u32(-1);
	m_extend			= false;
	m_armed				= false;
	// m_finish_index stays: a seek runs the same program, whose finish belongs to the recorded path. A
	// re-simulation runs another program: CkResim drops the samples from its changed tick on, and the
	// finish with them (TruncateFrom), before its run starts.
	ck.run_from			= c.tick;
	ck.mismatch_due		= false;
	ck.capture_due		= false;
	ck.refusal_logged	= false;
	ck.suspect_due		= false;
	ck.counted_prediction	= u32(-1);	// a new prediction begins (minor 11)
	CkSuspicionUndecided	("a restore");		// a decision of R4 belongs to the reload's world
	return true;
}

// ---------------------------------------------------------------------------------------------
// Seek and text.

// The checkpoint a seek to tick restores, or -1: the tick is reached by reload. The epoch rule (A3a) applies to the pick:
// a checkpoint of another epoch than the world's is never restored.
int CSession::CkSeekIndex(u32 tick) const
{
	return epoch_index(Ck(), CkSeekPick(tick));
}

// The checkpoint the seek policy names for tick before the epoch rule, or -1.
int CSession::CkSeekPick(u32 tick) const
{
	const SCheckpoints& ck	= Ck();
	if (!ck.enabled || m_selftest || ck.list.empty() || m_text_changed || AdvLiveRuns())
		return -1;
	// Beyond a work-range end the run ends at it, as by reload: the restore lies at or before the end, the
	// run stops after the end's sample with the horizon there (minor 8 of the whole-branch review).
	const u32 pick		= within_limit(tick, m_limit) != tick ? m_limit : tick;
	if (WorldEpochTick())
		return AdvCheckpointIndex(pick);	// an advanced world: the epoch checkpoint is its checkpoint 0
	if (tick == 0)
		return ck.list[0]->tick == 0 ? 0 : -1;
	std::vector<unsigned>	ticks;
	for (size_t i = 0; i < ck.list.size(); ++i)
		ticks.push_back		(ck.list[i]->tick);
	return PickCheckpoint	(ticks, pick);		// a stored state inside (restored tick, tick] (M9)
}

bool CSession::CkSeek(u32 tick)
{
	SCheckpoints& ck	= Ck();
	const SEpochDecision	rule = epoch_decision(ck, CkSeekPick(tick));
	if (rule.kind == eEpochReboot)
	{
		CkEpochReboot	(TasFrozenEpoch(), rule.target_epoch, tick, "seek");
		return false;
	}
	const int index		= rule.index;
	if (index < 0)
		return false;
	string128			error;
	if (!CkRestore((u32)index, error))
	{
		CkMismatch		(ck.list[index]->tick, error);
		CkFallback		(false);
		return false;
	}
	Msg					("%s checkpoint restored tick=%u for seek %u", c_log_prefix, m_cursor, tick);
	FlushLog			();
	if (tick == 0)
	{
		// The start point: the program starts on the first tick of the next run (RunTo).
		m_armed			= true;
		ck.run			= eCkRunNone;
		StopRun			();
		return true;
	}
	if (tick == m_cursor)
	{
		// The checkpoint at the target itself: the epoch of an advanced world (AdvCheckpointIndex).
		TASEdSwapProgram	(m_program);
		ck.run			= eCkRunNone;
		StopRun			();
		return true;
	}
	if (m_cursor == 0)
		m_armed			= true;				// the start point: the program starts on the first tick of the run (RunTo)
	else
		TASEdSwapProgram	(m_program);	// the execution state holds no program
	ck.run				= eCkRunSeek;
	ck.checked			= true;
	ck.check_until		= tick;
	ck.seek_tick		= tick;
	RunTo				(tick, eStateSimulating);
	return true;
}

// The token ticks of the samples before upto, from their dispatches, for the program just prepared.
void CSession::CkRebuildTokens(u32 upto)
{
	m_token_tick.assign		(m_token_text.size(), -1);
	m_token_resolve.assign	(m_token_text.size(), -1);
	for (u32 i = 0; i < upto && i < m_path.Size(); ++i)
	{
		const SSample& s	= m_path.At(i);
		STASEdTick			t;
		ZeroMemory			(&t, sizeof(t));
		t.cell_begin		= s.cell_begin;
		t.cell_end			= s.cell_end;
		t.ip				= s.cell_end;
		t.wait_kind			= s.wait_kind;
		t.running			= TRUE;
		RecordTickTokens	(t, (int)i);
	}
}

bool CSession::CkText()
{
	SCheckpoints& ck	= Ck();
	const bool frozen	= m_state == eStateEdit || m_state == eStateSimulating || m_state == eStatePlaying;
	// By checkpoint or by reload (the caller's StartReset when this declines), the actor returns to the
	// tick the playhead had after the horizon (CkAfterHorizon); the self-tests keep their own playhead.
	// A text that arrives during a run towards a target (a seek) returns to that target, not to the front
	// of the run (M4).
	// The user's tick (a seek run's target, not the world's tick on the way); none while the reload path
	// owns the return (m_text_return, Task 18 of plan 2).
	if (frozen && !m_selftest && !ck.selftest && m_path.Size() && ck.return_to == u32(-1) && m_text_return == u32(-1))
		ck.return_to	= UserPlayhead();
	if (AdvTextLeaves())
		return true;						// an edit before the epoch tick of an advanced world (TasEdAdvance.cpp)
	if (!CkTextGate())
		return AdvTextByReloadLeaves();		// an advanced world is left rather than run live by an edit
	LPCSTR file_name	= strrchr(m_info.script_path, '\\');
	file_name			= file_name ? file_name + 1 : m_info.script_path;
	const TASProgramId next	= TASEdCompileText(m_text.data(), (u32)m_text.size(), file_name);
	if (!next)
		return false;
	const u32 changed	= CkTextChanged(next);
	TASEdReleaseProgram	(next);
	if (changed == UINT_MAX)
		return false;
	if (m_state != eStateEdit)
		StopRun			();
	return CkResim(changed, ck.interactive) || AdvTextByReloadLeaves();
}

// The tests of CkText before it compiles the text (shared with TextGoesByReload): checkpoints on, no
// self-test, a frozen state, a program, no text change or re-run that a boot still carries, recorded
// samples and at least one checkpoint. FALSE: the text goes by reload.
bool CSession::CkTextGate() const
{
	const SCheckpoints& ck	= Ck();
	const bool frozen	= m_state == eStateEdit || m_state == eStateSimulating || m_state == eStatePlaying;
	return ck.enabled && !m_selftest && !ck.selftest && frozen && m_program && !m_text_changed && !m_rerun && m_path.Size() && !ck.list.empty()
		&& !AdvLiveRuns();
}

// The tick from which a run of the program next must be correct, clamped to the samples of the current
// program (shared by CkText and TextGoesByReload, so that both decide alike). UINT_MAX: no tick, the
// text goes by reload.
u32 CSession::CkTextChanged(TASProgramId next) const
{
	const int different	= TASEdFirstDifferentCell(m_program, next);
	const u32 old_size	= TASEdProgramCellCount(m_program);
	// The samples of the path, read in place (TextGoesByReload calls this in every frame of a drag whose text
	// is held back: no copy of the path per call, minor 12 of the whole-branch review). All of them belong
	// to the current program: a run from a restore for a text cuts the path at its changed tick before it
	// starts (CkResim), so no sample of the text before lies beyond the tick it checks up to (minor 13).
	const u32 known		= (u32)m_path.Size();
	if (!known)
		return UINT_MAX;
	u32 changed			= ChangedTick(&m_path.At(0), known, old_size, different);
	// An old program whose samples hold no cell range (a program without cells) gives no tick: the
	// clamp below would restore after its end, where a stopped run takes no new program (M8). The
	// reload does that.
	bool ranges			= false;
	for (u32 i = 0; i < known && !ranges; ++i)
		ranges			= m_path.At(i).cell_begin < m_path.At(i).cell_end;
	if (changed == UINT_MAX && !ranges)
		return UINT_MAX;
	if (changed >= known)
		changed			= known - 1;
	return changed;
}

// Whether a re-run of this text, asked now, would load the save again (fix round 3 of plan 2 Task 14):
// the tests of CkText and CkResim, without their effects, by the same functions (CkTextGate,
// CkTextChanged, CkResimServes). A reload ends a drag in progress, so the session's model holds the
// text of a drag back while this is TRUE and sends it at the release (CSessionModel::Flush); where a
// checkpoint serves the change the drag's texts go on at once. FALSE where the text joins a boot under
// way (it costs no reload of its own) and where it does not compile (the request is refused). A
// checkpoint that fails its restore still falls back to a reload; that cannot be known before.
bool CSession::TextGoesByReload(const std::string& text) const
{
	if (m_state == eStateIdle || m_state == eStateClosing || m_state == eStateBooting)
		return false;
	if (!CkTextGate())
		return true;
	LPCSTR file_name	= strrchr(m_info.script_path, '\\');
	file_name			= file_name ? file_name + 1 : m_info.script_path;
	const TASProgramId next	= TASEdCompileText(text.data(), (u32)text.size(), file_name);
	if (!next)
		return false;
	const u32 changed	= CkTextChanged(next);
	TASEdReleaseProgram	(next);
	return changed == UINT_MAX || !CkResimServes(changed, Ck().interactive);
}

// The checkpoint CkResim restores for a run that must be correct from tick changed on: interactive, the
// last one at or before the tick before the change (the preview window's anchor); else the one
// PickCheckpoint names. Both choose among the checkpoints at or before changed, which CkResim's
// CkDropFrom(changed + 1) keeps. -1: none. The epoch rule (A3a) applies to the pick.
int CSession::CkResimIndex(u32 changed, bool interactive) const
{
	return epoch_index(Ck(), CkResimPick(changed, interactive));
}

int CSession::CkResimPick(u32 changed, bool interactive) const
{
	const SCheckpoints& ck	= Ck();
	if (interactive)
	{
		const u32 anchor	= changed ? changed - 1 : 0;
		int index		= -1;
		for (size_t i = 0; i < ck.list.size() && ck.list[i]->tick <= anchor; ++i)
			index		= (int)i;
		return index;
	}
	if (WorldEpochTick())
		return AdvCheckpointIndex(changed);
	std::vector<unsigned>	ticks;
	for (size_t i = 0; i < ck.list.size(); ++i)
		ticks.push_back		(ck.list[i]->tick);
	return PickCheckpoint	(ticks, changed);
}

// Whether CkResim can serve changed by checkpoint. A run that had stopped before the checkpoint's tick
// cannot take the new program (TASEdSwapProgram does nothing on a stopped run), and the resolve tick of
// a wait that is the program's last cell is not rebuilt from the samples (M8): the reload does that.
bool CSession::CkResimServes(u32 changed, bool interactive) const
{
	const int index		= CkResimIndex(within_limit(changed, m_limit), interactive);
	return index >= 0 && Ck().list[index]->program_running;
}

// Restores a checkpoint for a run that must be correct from tick changed on, takes the program of
// Text() and runs to the horizon. interactive: from the anchor, without the overlap check, as a preview
// window.
bool CSession::CkResim(u32 changed, bool interactive)
{
	SCheckpoints& ck	= Ck();
	// Beyond a work-range end the samples of the new text begin after the end, where the run stops, as a
	// reload ends the same text (within_limit).
	changed				= within_limit(changed, m_limit);
	CkDropFrom			(changed + 1);
	const int index		= CkResimIndex(changed, interactive);
	if (interactive)
	{
		const u32 anchor	= changed ? changed - 1 : 0;
		if (!ck.interacted && (index < 0 || anchor - ck.list[index]->tick > c_anchor_near))
			ck.capture_force	= anchor;
		ck.interacted	= true;
		if (ck.interact_changed == u32(-1) || changed < ck.interact_changed)
			ck.interact_changed	= changed;
	}
	if (!CkResimServes(changed, interactive))
	{
		const SEpochDecision	rule = epoch_decision(ck, CkResimPick(changed, interactive));
		if (rule.kind == eEpochReboot)
			CkEpochReboot	(TasFrozenEpoch(), rule.target_epoch, changed, interactive ? "text_preview" : "text");
		return false;
	}
	string128			error;
	if (!CkRestore((u32)index, error))
	{
		CkMismatch		(ck.list[index]->tick, error);
		CkFallback		(false);
		return false;
	}
	if (!PrepareProgram(false))
		return false;
	AdvSetBreakCell		();					// an advanced world: the frozen stop list from its epoch on
	CkRebuildTokens		(m_cursor);
	// The samples from the changed tick on, and a finish there, are the old text's (C1, I2 of the deep
	// review): they go before the run starts, so that the new program's finish is recorded where it
	// happens, and a run that ends earlier (at the work-range end) leaves nothing of the old text
	// behind. TruncateFrom does not move the playhead, which could point past the shortened path
	// until the first new sample.
	TruncateFrom		(changed);
	m_playhead			= m_cursor;
	m_rerun_differs		= u32(-1);		// a re-run difference of the old text says nothing of this one (M3), as after ResetRun
	if (m_cursor == 0)
		m_armed			= true;
	else
		TASEdSwapProgram	(m_program);
	m_status.status		= eStatusSimulating;
	m_status.horizon	= eHorizonNone;
	m_status.reason[0]	= 0;
	m_rejudge_due		= false;
	ck.run				= interactive ? eCkRunPreview : eCkRunText;
	ck.checked			= !interactive;
	ck.check_until		= changed;
	ck.preview			= interactive;
	ck.preview_from		= changed;
	ck.preview_landed	= false;
	ck.preview_clock.Start();
	Msg					("%s checkpoint restored tick=%u for text changed_tick=%u%s", c_log_prefix, m_cursor, changed, interactive ? " preview" : "");
	FlushLog			();
	RunTo				(u32(-1), eStateSimulating);
	return true;
}

// ---------------------------------------------------------------------------------------------
// The checks.

bool CSession::CkPushSample()
{
	if (!m_ck || m_ck->run == eCkRunNone)
		return false;
	SCheckpoints& ck	= *m_ck;
	// In every tick of a run for a text the answer "up to which tick does the present run hold" never
	// exceeds the cursor (Task 18 of plan 2): the old text's samples from the changed tick on are cut
	// before the run (CkResim), so none stands beyond it. A line for the scenarios when it does.
	if ((ck.run == eCkRunText || ck.run == eCkRunPreview) && SimulatedTo() > m_cursor)
		Msg				("%s checkpoint run answers beyond its cursor: cursor=%u simulated_to=%u path=%u", c_log_prefix, m_cursor, SimulatedTo(), (u32)m_path.Size());
	if (m_cursor >= ck.check_until)
	{
		// From the changed tick on the samples are the new text's. In the frame of the changed tick the
		// answer is the cursor (a log line for the scenarios).
		if ((ck.run == eCkRunText || ck.run == eCkRunPreview) && m_cursor == ck.check_until)
			Msg			("%s checkpoint run at its changed tick: cursor=%u simulated_to=%u path=%u", c_log_prefix, m_cursor, SimulatedTo(), (u32)m_path.Size());
		if (ck.run == eCkRunText || ck.run == eCkRunPreview)
			m_compare	= false;
		return false;
	}
	if (ck.checked || m_cursor >= m_path.Size())
		return false;
	// A preview window takes the samples before its tick as recorded.
	m_playhead			= m_cursor++;
	Changed				();
	ApplyPerturb		(m_playhead);
	return true;
}

bool CSession::CkSampleDiffers(LPCSTR field)
{
	SCheckpoints& ck	= Ck();
	string128			name;
	sprintf_s			(name, sizeof(name), "sample.%s", field);
	// Inside the checked stretch of a restored run: the overlap check (E3 of the self-test is checked to
	// the end of the path).
	if (ck.run != eCkRunNone && ck.checked && m_cursor < ck.check_until)
	{
		if (ck.run == eCkRunSelftest)
			return EdSelftestSampleDiffers(name);
		CkMismatch		(m_cursor, name);
		return true;
	}
	// R3: any other compare run of a world that descends from a restore (beyond the checked stretch, in
	// play, in a seek forward, in the growth of a work range): the restore is suspected, and nothing of
	// the recorded path is replaced.
	if (CkFromRestore())
	{
		CkSuspect		(m_cursor, name);
		return true;
	}
	// R4: the reload of a suspicion differs at or before the remembered tick: the path itself did not
	// reproduce. The rules of a re-run that differs apply (or R5, CkPredictionDiffers), and nothing is
	// counted for the suspicion.
	if (ck.suspect_tick != u32(-1))
	{
		Msg				("%s checkpoint suspicion at tick %u ends: the reload differs at tick %u field %s", c_log_prefix, ck.suspect_tick, m_cursor, name);
		FlushLog		();
		ck.suspect_tick	= u32(-1);
	}
	// The recorded samples from this tick on are replaced: the checkpoints there describe the old path.
	CkDropFrom			(m_cursor);
	return false;
}

// R5: a reloaded world differs from a recorded sample that was recorded in a world restored from a
// checkpoint: the prediction from that checkpoint was wrong. A mismatch of K13 (line and count), not a
// re-run difference: PushSample replaces the samples from here on as for a re-run difference, without
// its warning and without using up the one difference a request tolerates; the run returns to its
// target after the horizon by the checkpoints' own return (CkAfterHorizon).
bool CSession::CkPredictionDiffers(LPCSTR field)
{
	// A reload of an advanced world runs its live part again, which nothing makes repeat: a difference there
	// says nothing of a checkpoint, and R5 counts nothing (the rules of a re-run that differs apply; a
	// minor finding of the review of plan 3 Task 9). Its frozen part descends from the epoch's restore, R3.
	if (WorldEpochTick())
		return false;
	if (CkFromRestore() || m_cursor >= m_path.Size() || !(m_path.At(m_cursor).flags & kSampleFlagFromRestore))
		return false;
	SCheckpoints& ck	= Ck();
	string128			name;
	sprintf_s			(name, sizeof(name), "sample.%s", field);
	if (ck.counted_prediction != u32(-1))
	{
		// The fallback's reload of a mismatch that blamed this prediction: counted there (minor 11).
		Msg				("%s the path predicted from a checkpoint is replaced from tick %u field %s: its mismatch was counted at tick %u", c_log_prefix, m_cursor, name, ck.counted_prediction);
		FlushLog		();
		ck.counted_prediction	= u32(-1);
	}
	else
		CkCountMismatch	(m_cursor, name, " in a path predicted from a checkpoint", "the path predicted from a checkpoint is replaced");
	if (m_target != u32(-1) && ck.return_to == u32(-1) && m_text_return == u32(-1))
		ck.return_to	= m_target;
	return true;
}

// A compare run of a world that comes from a reload found the sample equal (fix round 4, ruling on I-B of the
// re-review): a reload has vouched for it, and it is no longer a prediction from a checkpoint. R5 holds only
// for samples no reload has compared yet; a later difference there is a re-run difference.
void CSession::CkVouch()
{
	if (CkFromRestore() || m_cursor >= m_path.Size() || !(m_path.At(m_cursor).flags & kSampleFlagFromRestore))
		return;
	m_path.ClearFlags		(m_cursor, kSampleFlagFromRestore);
}

// R3: what the run was asked for is remembered, so that the reload carries it out: a run towards a target
// stops there (a seek, the growth of a work range with its extension), play goes on from the tick after
// the difference (or ends at the horizon when that is the path's last tick), a run to the horizon ends
// there. The fallback runs on the boundary (CkAfterTick).
void CSession::CkSuspect(u32 tick, LPCSTR field)
{
	SCheckpoints& ck	= Ck();
	ck.suspect_due		= true;
	ck.suspect_tick		= tick;
	strcpy_s			(ck.suspect_field, sizeof(ck.suspect_field), field);
	ck.suspect_play		= m_state == eStatePlaying;
	ck.suspect_speed	= m_play_speed;
	ck.suspect_extend	= m_extend;
	if (ck.suspect_play)
		ck.suspect_target	= tick + 1 < (u32)m_path.Size() - 1 ? tick + 1 : u32(-1);
	else
		ck.suspect_target	= m_target;
	m_compare			= false;
}

// R3, on the boundary after the differing sample: all checkpoints dropped, the request carried out by a
// reload with the text unchanged, every sample compared; that reload decides (CkAfterTick, R4).
void CSession::CkSuspectFallback()
{
	SCheckpoints& ck	= Ck();
	ck.suspect_due		= false;
	if (WorldEpochTick())
	{
		// An advanced world: no reload reproduces it, so none can decide; the world is left (TasEdAdvance.cpp).
		Msg				("%s checkpoint suspected at tick %u field %s in an advanced world", c_log_prefix, ck.suspect_tick, ck.suspect_field);
		FlushLog		();
		CkDropFrom		(0);
		ck.run			= eCkRunNone;
		ck.preview		= false;
		AdvRuleLeaves	(ck.suspect_target);
		return;
	}
	Msg					("%s checkpoint suspected at tick %u field %s: the save is loaded again to decide", c_log_prefix, ck.suspect_tick, ck.suspect_field);
	FlushLog			();
	CkDropFrom			(0);
	ck.run				= eCkRunNone;
	ck.preview			= false;
	const u32 target	= ck.suspect_target;
	// The boot that decides is noted only when it is certain: a refused reload leaves no decision behind,
	// for a later boot to take (minor 7 of the whole-branch review).
	if (!SaveForReload())
	{
		CkSuspicionUndecided	("the save cannot be loaded");
		return;
	}
	m_extend			= ck.suspect_extend;
	ck.suspect_boot		= true;
	StartReset			(target, false);
	if (ck.suspect_play && target != u32(-1))
	{
		m_req_play		= true;
		m_req_play_speed	= ck.suspect_speed;
	}
}

// A mismatch of spec K13: its line, its toast, its count; the second of the session switches the
// checkpoints off.
void CSession::CkCountMismatch(u32 tick, LPCSTR field, LPCSTR where, LPCSTR toast_text)
{
	SCheckpoints& ck	= Ck();
	++ck.mismatches;
	const bool off		= ck.mismatches >= 2;
	if (off)
	{
		ck.enabled		= false;
		CkDropFrom		(0);
	}
	Msg					("%s checkpoint mismatch at tick %u field %s%s%s", c_log_prefix, tick, field, where, off ? ": checkpoints are off for this session" : "");
	FlushLog			();
	string256			toast;
	sprintf_s			(toast, sizeof(toast), "checkpoint mismatch at tick %u: %s%s", tick, toast_text, off ? "; checkpoints are off for this session" : "");
	CkToast				(toast, 2);
}

void CSession::CkMismatch(u32 tick, LPCSTR field)
{
	SCheckpoints& ck	= Ck();
	ck.mismatch_due		= true;
	ck.mismatch_tick	= tick;
	strcpy_s			(ck.mismatch_field, sizeof(ck.mismatch_field), field);
	m_compare			= false;
}

// After a mismatch, on a tick boundary: all checkpoints dropped, the request carried out by reload.
void CSession::CkFallback(bool reload)
{
	SCheckpoints& ck	= Ck();
	ck.mismatch_due		= false;
	CkCountMismatch		(ck.mismatch_tick, ck.mismatch_field, "", "the save is loaded again");
	// A recorded sample that a restored world predicted was met: the count blames that prediction, and the
	// reload below that contradicts the same samples counts nothing more (minor 11).
	ck.counted_prediction	= !strncmp(ck.mismatch_field, "sample.", 7) && ck.mismatch_tick < m_path.Size()
							&& (m_path.At(ck.mismatch_tick).flags & kSampleFlagFromRestore) ? ck.mismatch_tick : u32(-1);
	CkDropFrom			(0);
	const ECkRun run	= ck.run;
	ck.run				= eCkRunNone;
	ck.preview			= false;
	if (!reload)
		return;
	if (AdvRuleLeaves(run == eCkRunSeek ? ck.seek_tick : u32(-1)))
		return;								// an advanced world is left (TasEdAdvance.cpp)
	if (run == eCkRunSeek)
		StartReset		(ck.seek_tick, false);
	else
		StartReset		(u32(-1), true);	// the text: recorded anew; the playhead is reached after the horizon (return_to)
}

bool CSession::CkAfterTick()
{
	SCheckpoints& ck	= Ck();
	if (ck.perf_on)
	{
		ck.perf_ms		+= ck.perf_clock.GetElapsed_sec() * 1000.f;
		++ck.perf_ticks;
	}
	if (StateFaultTick())
		ck.fault_due	= true;
	if (AdvAfterTick())
		return true;						// a run whose world is live ended (TasEdAdvance.cpp)
	if (ck.mismatch_due)
	{
		CkFallback		(true);
		return true;
	}
	if (ck.suspect_due)
	{
		CkSuspectFallback	();
		return true;
	}
	const u32 at		= m_cursor;
	// R4: the reload of a suspicion reproduced the recorded samples up to and including the remembered
	// tick: the restore was wrong, a mismatch of K13 that showed after the checked stretch.
	if (ck.suspect_tick != u32(-1) && !CkFromRestore() && m_compare && at > ck.suspect_tick)
	{
		const u32 tick	= ck.suspect_tick;
		ck.suspect_tick	= u32(-1);
		CkCountMismatch	(tick, ck.suspect_field, " after the checked stretch", "the restored world left the recorded path after the checked stretch");
	}
	// The state at a checkpoint the restored run passes is the stored one.
	if (ck.run != eCkRunNone && ck.checked && at > ck.run_from && at <= ck.check_until)
		for (size_t i = 0; i < ck.list.size(); ++i)
		{
			if (ck.list[i]->tick != at)
				continue;
			// A run that reaches a stored tick with a dead actor or without a physics character has left the
			// stored state: a mismatch, not a capture (M5).
			SStateBlob	now;
			string128	field;
			string128	why;
			const bool capturable	= StateCanCapture(why);
			if (capturable)
				StateCapture(now, false);
			else
				_snprintf_s(field, sizeof(field), _TRUNCATE, "state.capture (%s)", why);
			// A3a: the run reached the stored tick with another number of the frozen loot's operations.
			const bool epoch_same	= ck.list[i]->epoch == TasFrozenEpoch();
			if (capturable && !epoch_same)
				_snprintf_s(field, sizeof(field), _TRUNCATE, "epoch (%u, stored %u)", TasFrozenEpoch(), ck.list[i]->epoch);
			if (!capturable || !epoch_same || !StateEqual(ck.list[i]->blob, now, field))
			{
				if (ck.run == eCkRunSelftest)
				{
					EdSelftestStateDiffers(field);
					return true;
				}
				CkMismatch	(at, field);
				CkFallback	(true);
				return true;
			}
			break;
		}
	// Captures: every tas_editor_checkpoint_ticks ticks, on the boundary after a tick on which a wait
	// resolved, at the anchor of an interaction, and on the next possible boundary after one refused.
	if (ck.enabled && TasEdWorldFrozen() && at > 0)
	{
		bool due		= ck.capture_due || at % (u32)g_tas_editor_checkpoint_ticks == 0 || at == ck.capture_force;
		for (size_t t = 0; !due && t < m_token_resolve.size(); ++t)
			due			= m_token_resolve[t] == (int)at - 1;
		bool exists		= false;
		for (size_t i = ck.list.size(); i > 0 && !exists; --i)
			exists		= ck.list[i - 1]->tick == at;
		// A boundary at which the run stops at its target or at the work-range end: the sample of the tick
		// that just ran there is counted after this capture would be taken (CountWaitSample), and CkFresh,
		// which gives a fresh capture the counted values, never runs on it (M2). The capture is taken on the
		// next boundary instead.
		const bool stops	= (m_target != u32(-1) && m_path.Size() && at >= (m_target < m_path.Size() ? m_target : (u32)m_path.Size() - 1))
							|| (m_limit != u32(-1) && at >= 1 && at - 1 >= m_limit);
		if (due && !exists && stops)
		{
			ck.capture_due	= true;
			due			= false;
		}
		string128		why;
		if (due && !exists)
		{
			if (StateCanCapture(why))
				CkCapture	(false);
			else
			{
				ck.capture_due	= true;
				// The reason, once until the next capture, restore or boot.
				if (!ck.refusal_logged)
				{
					ck.refusal_logged	= true;
					Msg		("%s checkpoint refused at tick %u: %s", c_log_prefix, at, why);
					FlushLog();
				}
			}
		}
	}
	// The preview window: until the first landing after its tick and the next resolved wait after that,
	// at most c_preview_max ticks. A newer text then takes its place.
	if (ck.preview && at > ck.preview_from + 1 && at <= m_path.Size())
	{
		const SSample& s	= m_path.At(at - 1);
		const SSample& p	= m_path.At(at - 2);
		bool end		= at - ck.preview_from >= c_preview_max;
		if (!ck.preview_landed && p.airborne && !s.airborne)
			ck.preview_landed	= true;
		else if (ck.preview_landed)
			for (size_t t = 0; !end && t < m_token_resolve.size(); ++t)
				end		= m_token_resolve[t] == (int)at - 1;
		if (end)
		{
			ck.preview	= false;
			Msg			("%s preview window ticks=%u ms=%u", c_log_prefix, at - ck.preview_from, (u32)(ck.preview_clock.GetElapsed_sec() * 1000.f));
			FlushLog	();
			if (m_req_text)
			{
				// The run stops on this boundary: its sample counts once in the wait bookkeeping, and a
				// checkpoint captured here takes the counted values (CountWaitSample, CkFresh), as on a
				// boundary at which a run goes on (minor 4 of the whole-branch review).
				CountWaitSample	();
				CkFresh	();
				StopRun	();
				return true;
			}
		}
	}
	if (ck.perf_on)
		ck.perf_clock.Start();
	return false;
}

// A checkpoint captured on this boundary (CkAfterTick) took the wait bookkeeping before CheckHorizon
// counted the sample of the tick that just ran; it gets the counted values, as a run that goes on has.
// On a boundary at which the run stops at its target CheckHorizon does not run, and neither does this:
// CkAfterTick takes no capture there.
void CSession::CkFresh()
{
	SCheckpoints& ck	= Ck();
	if (!ck.fresh)
		return;
	if (ck.fresh->tick == m_cursor)
	{
		ck.fresh->wait_since	= m_wait_since;
		ck.fresh->wait_ip		= m_wait_ip;
		ck.fresh->wait_kind		= m_wait_kind;
		ck.fresh->rest_ticks	= m_rest_ticks;
		ck.fresh->program_running	= m_program_running;
	}
	ck.fresh			= 0;
}

void CSession::CkAfterHorizon()
{
	AdvAfterHorizon		();					// a run that ended with the world live (TasEdAdvance.cpp)
	SCheckpoints& ck	= Ck();
	if (ck.preview)
	{
		ck.preview		= false;
		Msg				("%s preview window ticks=%u ms=%u", c_log_prefix, m_cursor > ck.preview_from ? m_cursor - ck.preview_from : 0,
						 (u32)(ck.preview_clock.GetElapsed_sec() * 1000.f));
	}
	if (ck.run == eCkRunSelftest)
		EdSelftestAfterHorizon();
	ck.run				= eCkRunNone;
	if (ck.first_run)
	{
		ck.first_run	= false;
		ck.first_boot.clear		();
		ck.first_boot_ticks.clear	();
		for (size_t i = 0; ck.first_boot_captured && i < ck.list.size() && i < c_first_boot_kept; ++i)
		{
			ck.first_boot.push_back			(ck.list[i]->blob);
			ck.first_boot_ticks.push_back	(ck.list[i]->tick);
		}
		// Spec K14, X1: the session opens on tick 0, in both start modes: the actor is returned there by a
		// seek to 0, which restores checkpoint 0 where tick 0 has one; where it is reload-only (the early
		// start mode) the return is lazy (below).
		// The one writer of return_to without the m_text_return guard (Task 18 of plan 2, fix round 1):
		// none is needed. ContinueAfterHorizon runs before this at every horizon (FinishRun) and has
		// consumed m_text_return, so both never hold a tick at once; and a text that joined the first
		// boot or the first run noted UserPlayhead() there, which is 0 (the opening) unless a seek
		// waits, and a waiting seek wins over both returns.
		if (ck.return_to == u32(-1) && m_state == eStateEdit && m_path.Size())
			ck.return_to	= 0;
	}
	LogCheckpoints		();
	if (m_state != eStateEdit || ck.return_to == u32(-1) || !m_path.Size())
		return;
	// The actor returns to the tick the playhead had, clamped to the new path.
	if (m_req_text || ck.interactive)
		return;							// the next text run returns there, or CkPlan once the interaction ends without one
	CkReturn			();
}

// The checkpoint layer's return, consumed: after a horizon (CkAfterHorizon), or in Edit once nothing
// else will (CkPlan: an interaction that ended without a text, Task 18 of plan 2 fix round 1).
void CSession::CkReturn()
{
	SCheckpoints& ck	= Ck();
	u32 tick			= ck.return_to;
	ck.return_to		= u32(-1);
	if (m_req_seek)
		return;							// the user's seek wins
	if (tick >= m_path.Size())
		tick			= (u32)m_path.Size() - 1;
	// A return to a tick that only a reload reaches is lazy (fix round 3, P3): two loads for every edit with
	// the playhead on the early start mode's tick 0 cost seconds. The world stays where the run ended and
	// its checkpoints stay valid; the playhead goes to the tick, and ActorAtPlayhead() answers FALSE (the
	// shell draws the ghost at the playhead). Whatever needs the world at the playhead reloads then: play,
	// a step or a seek, a live run, a verification, the self-test (ApplyTimeRequests, StartLive, the
	// self-test's boots). A text change needs no world at the playhead: it restores a checkpoint.
	if (tick < m_cursor && CkSeekIndex(tick) < 0)
	{
		m_playhead		= tick;
		Changed			();
		Msg				("%s return to tick %u waits: the world stays at tick %u until it is needed there", c_log_prefix, tick, m_cursor);
		FlushLog		();
		return;
	}
	m_req_seek			= true;
	m_req_seek_tick		= tick;
}

void CSession::SetInteractive(bool on)
{
	SCheckpoints& ck	= Ck();
	if (on == ck.interactive)
		return;
	ck.interactive		= on;
	Msg					("%s interactive %s", c_log_prefix, on ? "on" : "off");
	FlushLog			();
	if (!on && ck.interacted)
		ck.recheck_due	= true;
	if (on)
	{
		// A drag begun while the re-check of the one before is still due keeps that one's earliest changed
		// tick: the re-check covers the unchecked stretches of both (minor 1 of the whole-branch review).
		ck.interacted	= false;
		if (!ck.recheck_due)
			ck.interact_changed	= u32(-1);
	}
}

void CSession::CkPlan()
{
	SCheckpoints& ck	= Ck();
	if (m_state == eStateEdit && ck.run != eCkRunNone && ck.run != eCkRunSelftest)
		ck.run			= eCkRunNone;
	// R4: the reload of a suspicion stands in Edit without having passed the remembered tick (a newer
	// request replaced it): nothing was decided, nothing is counted.
	if (m_state == eStateEdit && ck.suspect_tick != u32(-1) && !ck.suspect_due && !ck.suspect_boot)
		CkSuspicionUndecided	("the session stands in Edit before it");
	// The test switch's delayed fault, on the boundary its batch ended at (CkSliceMs).
	if (ck.fault_due)
	{
		ck.fault_due	= false;
		StateFaultApply	();
	}
	if (ck.perf_on)
		ck.perf_clock.Start();
	EdSelftestPlan		();
	// The interaction ended: its last text once more, as a normal, checked re-simulation from the earliest
	// changed tick of the interactions since the last re-check, from checkpoints the interactions did not
	// capture (CkDropInteraction).
	if (ck.recheck_due && !ck.interactive && !m_req_text && !ck.preview && (m_state == eStateEdit || m_state == eStateSimulating))
	{
		ck.recheck_due	= false;
		ck.interacted	= false;
		u32 changed		= ck.interact_changed;
		ck.interact_changed	= u32(-1);
		const u32 dropped	= CkDropInteraction();
		if (!m_path.Size())
			return;
		if (changed >= m_path.Size())
			changed		= (u32)m_path.Size() - 1;
		// The user's tick, not the world's tick of a run under way; none while the reload path owns
		// the return (m_text_return, Task 18 of plan 2).
		if (ck.return_to == u32(-1) && m_text_return == u32(-1))
			ck.return_to	= UserPlayhead();
		if (m_state != eStateEdit)
			StopRun		();
		Msg				("%s interactive edits end: checked re-simulation from tick %u, %u checkpoint%s of the interaction dropped", c_log_prefix, changed, dropped, dropped == 1 ? "" : "s");
		FlushLog		();
		// In an advanced world the reload would run the world live up to the epoch: the edit leaves it
		// instead (spec W7, AdvTextByReloadLeaves).
		if ((!ck.enabled || !CkResim(changed, false)) && !AdvTextByReloadLeaves())
			StartReset	(u32(-1), true);
		return;
	}
	// A return noted for a run whose horizon came while an interaction was open (CkAfterHorizon keeps it
	// for the interaction's re-check): when the interaction ends without a text no re-check comes, and
	// the return is made here (Task 18 of plan 2, fix round 1, D-I1). Without it the playhead stays
	// pinned to the return, ActorAtPlayhead() answers FALSE and the self-test waits without end.
	if (m_state == eStateEdit && ck.return_to != u32(-1) && m_path.Size() && !ck.interactive && !m_req_text && !ck.recheck_due
		&& ck.run == eCkRunNone && !ck.preview && !ck.mismatch_due && !ck.suspect_due)
		CkReturn		();
}

// The user's playhead (the front end's IEditorModel::Playhead, TasEdSessionModel.cpp; fix round 2 of
// plan 2 Task 14, D2): Playhead() is the tick the world stands at, and every sample of a frozen run
// moves it; the tick the user's playhead has is, in this order, a seek the user asked for that waits,
// the target of a seek run under way (by checkpoint or by reload), the user's tick before a text that
// re-runs by reload (m_text_return, fix round 3: kept after its horizon), the tick the playhead returns
// to after a re-simulation (the checkpoint layer's return or the reload path's return after a
// difference), tick 0 during the session's first run, else the world's tick. In a live run (its boot
// included) it is the tick the run started from, where Edit returns. It is not cut to the path: a
// re-simulation drops the recorded samples from the first one that differs, and the user's tick may
// lie beyond the samples the run has made so far (the request is clamped when it is applied).
bool CSession::WorldAtPlayhead() const
{
	return m_cursor == m_playhead || m_cursor == m_playhead + 1;
}

u32 CSession::UserPlayhead() const
{
	const SCheckpoints* ck	= m_ck;
	u32 tick				= m_playhead;
	if (m_state == eStateLiveBoot || m_state == eStateLive)
		tick				= m_live_return;
	else if (m_req_seek)
		tick				= m_req_seek_tick;
	else if (m_state == eStateSimulating && ck && ck->run == eCkRunSeek)
		tick				= ck->seek_tick;
	else if ((m_state == eStateSimulating || m_state == eStateBooting) && m_target != u32(-1) && !m_extend)
		tick				= m_target;
	else if (m_text_return != u32(-1))
		tick				= m_text_return;
	else if (ck && ck->return_to != u32(-1))
		tick				= ck->return_to;
	else if (m_return_to != u32(-1))
		tick				= m_return_to;
	else if (m_state == eStateFirstRun || (ck && ck->first_run))
		tick				= 0;
	return tick;
}

}
