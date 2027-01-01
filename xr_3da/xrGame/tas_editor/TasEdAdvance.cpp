#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdCheckpoints.h"
#include "TasEdWorld.h"
#include "../TasFrozenWindows.h"
#include "TasEdPhysics.h"
#include "core/TasEdHorizon.h"
#include "core/TasEdCheckpointPolicy.h"

extern BOOL g_tas_grenade_stable;           // console_commands.cpp: tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S1)

// Past the horizon (plan 3 Task 9; spec 7.6, 7.7, W7, W9, W10): advancing the world and the live
// prediction. Members of CSession; the state is this file's own, for the one session there is.
//
// The frozen world cannot run some items truthfully, so a prediction stops before such an item (a
// horizon). An advance goes past it: the save is loaded again and the program runs from its start with
// the world live, at the fast pace and with the live run's stop list, its samples recorded anew as the
// path (each with kSampleFlagLive), until the wait of the chosen node resolves or the world stands at the
// chosen tick. On that boundary the batch ends; the next PlanFrame freezes the world there (the epoch
// tick), sets the frozen stop list from the cell the program stands at, captures the epoch checkpoint and
// restores it at once: the world predicted on from there descends from a restore like any other (ruling
// R1 of the checkpoints), and so does every later restore of the epoch, whose run then starts as the
// first one did. The prediction goes on frozen to its horizon, and the playhead returns to the epoch:
//   [tas_editor] advance to node <n> | advance to tick <t>
//   [tas_editor] advanced: the world is frozen again at tick <e>
// A run that ends before its target (the script's end, the break cell of the live stop list, the actor's
// death, a level changer, a pause) freezes the world where it ended; the epoch is that tick. So does a
// reload of an advanced world whose live part ends before the epoch (the old epoch is dropped).
//
// In an advanced world the checkpoints before the epoch are gone (every boot drops them all) and the
// epoch checkpoint takes the part of checkpoint 0 (AdvCheckpointIndex). A reload of an advanced world (a
// reset, the return of a live run, a seek no checkpoint serves, the return after a re-run difference) runs
// live up to the epoch tick, every sample compared, and freezes there as the advance did. What leaves the
// advanced world, with the line "[tas_editor] the advanced world was left: <why>", the epoch 0 and the path
// predicted anew from a reload in the frozen world of the start (the horizon is back; the user advances
// again): a seek before the epoch tick, an edit whose changed tick lies before it (spec W7), and every
// reload the rules of a restored world carry a request out by (the fallback of a checkpoint mismatch,
// counted as before; a suspicion of ruling R3, which no reload can decide here and which ends undecided).
//
// The live prediction (tas_editor_prediction live): every run from a reload keeps the world live, with
// the live stop list, and no checkpoint is captured or used; a re-simulation is such a run, and its end
// writes "[tas_editor] live ended: <reason> ticks=<n> (live prediction)". A switch of the mode takes
// effect the next time the session stands in Edit, plays or simulates (a run under way is stopped: the
// reload throws its result away), not during a boot, a live run or a self-test: all checkpoints are
// dropped and the path is simulated anew from a reload in the new mode, the playhead returned after the
// horizon; in an advanced world that reload is a leave (fix round 1, review finding 1). A switch whose
// reload is refused (the save is gone) is taken back.
//
// A change of tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S12) is carried out the same way at the same
// points (EnvApplyGrenadeStable), except that a refused reload leaves the user's switch as typed: the path keeps the value
// it was made with (m_env_grenade_stable), and the refused value is not tried again until the path is recorded anew. A
// change no Edit frame saw is caught at the end of a Verify live run (FinishLive: not judged) and at the next takeover
// (EnvTakeOverGrenadeStable: the boot records the path anew).

namespace tased {

namespace {
	const char* const	c_log_prefix	= "[tas_editor]";

	struct SAdvance {
		bool			live_prediction;	// the mode asked for (LivePrediction, the dump, the menu)
		bool			live_runs;			// the mode the runs from a reload use: live_prediction from the switch's reload on (AdvApplyMode)
		bool			req;				// an advance waits for the session to stand in Edit
		int				req_node;			// as the dump numbers the nodes (1 the first wait), -1 for a tick
		u32				req_tick;
		int				run_node;			// the node of the advance under way (req_node at its start; a newer request does not change it), -1
		bool			advancing;			// the run of an advance: its end is not decided yet
		int				target_token;		// that run ends when this wait token resolves, -1
		u32				target_tick;		// or when the world stands at this tick, u32(-1)
		u32				epoch;				// the tick the world was frozen at; 0: the frozen world of the start
		u32				epoch_ip;			// the cell the program stood at on the epoch: the frozen stop list is looked up from it
		bool			live_run;			// the run under way started with the world live (AdvTakeOverLive)
		bool			freeze_due;			// the live part ends on the boundary freeze_tick: AdvPlan freezes the world
		u32				freeze_tick;
		bool			rejudge;			// the path was recorded anew: the kept live run is judged again at the next horizon
		std::string		changer;			// a level changer met the live world: the run ends on the next boundary
	};
	SAdvance s_adv;

	void clear(SAdvance& a, bool keep_mode)
	{
		a.live_prediction	= keep_mode && a.live_prediction;
		a.live_runs			= keep_mode && a.live_runs;
		a.req				= false;
		a.req_node			= -1;
		a.req_tick			= u32(-1);
		a.run_node			= -1;
		a.advancing			= false;
		a.target_token		= -1;
		a.target_tick		= u32(-1);
		a.epoch				= 0;
		a.epoch_ip			= 0;
		a.live_run			= false;
		a.freeze_due		= false;
		a.freeze_tick		= 0;
		a.rejudge			= false;
		a.changer.clear		();
	}
}

// ---------------------------------------------------------------------------------------------
// Requests and answers.

void CSession::RequestAdvance(int node, u32 tick)
{
	if (node <= 0 && (tick == u32(-1) || tick == 0))
	{
		Msg					("%s error: advance: a node from 1 or a tick from 1 is needed", c_log_prefix);
		FlushLog			();
		return;
	}
	s_adv.req			= true;
	s_adv.req_node		= node > 0 ? node : -1;
	s_adv.req_tick		= node > 0 ? u32(-1) : tick;
}

u32 CSession::WorldEpochTick() const
{
	return s_adv.epoch;
}

bool CSession::LivePrediction() const
{
	return s_adv.live_prediction;
}

// The mode asked for; AdvPlan carries the switch out by a reload the next time the session stands in
// Edit or plays (AdvApplyMode). The live prediction has no frozen world and so no advanced one.
void CSession::SetLivePrediction(bool on)
{
	if (s_adv.live_prediction != on)
	{
		s_adv.live_prediction	= on;
		if (on)
			s_adv.req		= false;
		Changed				();
	}
	Msg						("%s prediction %s", c_log_prefix, on ? "live" : "frozen");
	FlushLog				();
}

bool CSession::AdvPending() const
{
	// A change of tas_grenade_stable waits for its reload like a switch of the mode (S12): the session is not settled in Edit
	// with a path of the other value before AdvPlan has carried it out (a refused value is not waited for).
	const bool env_due		= m_state != eStateIdle && m_state != eStateClosing && EnvGrenadeStableDiffers()
							&& (g_tas_grenade_stable ? 1 : 0) != m_env_refused;
	return s_adv.req || s_adv.freeze_due || s_adv.live_prediction != s_adv.live_runs || env_due;
}

// A switch of the prediction mode (fix round 1, review finding 1): nothing of the path or of the world
// before it belongs to the new mode. All checkpoints are dropped (the boot drops them), the path is
// simulated anew from a reload with the world as the mode wants it, and the playhead is returned after
// the horizon. In an advanced world that reload leaves it (spec W7: the live prediction has no frozen
// world to advance, and the frozen one starts at tick 0 again).
void CSession::AdvApplyMode()
{
	const bool live			= s_adv.live_prediction;
	const u32 back			= UserPlayhead();	// before the stop: a seek under way returns to its target
	if (m_state == eStatePlaying || m_state == eStateSimulating)
		StopRun				();
	// A refused reload (the save is gone) takes the switch back: no world stands under the other mode's name
	// (minor finding of the re-review).
	if (!SaveForReload())
	{
		s_adv.live_prediction	= s_adv.live_runs;
		Msg					("%s prediction stays %s: the save cannot be loaded", c_log_prefix, s_adv.live_runs ? "live" : "frozen");
		FlushLog			();
		Changed				();
		return;
	}
	s_adv.live_runs			= live;
	if (s_adv.epoch)
	{
		AdvLeave			(back, live ? "the prediction is live from here on" : "the prediction is frozen from here on");
		return;
	}
	Msg						("%s prediction %s: the path is simulated anew from a reload", c_log_prefix, live ? "live" : "frozen");
	FlushLog				();
	s_adv.advancing			= false;
	s_adv.target_token		= -1;
	s_adv.target_tick		= u32(-1);
	s_adv.freeze_due		= false;
	s_adv.rejudge			= true;
	CkDropFrom				(0);
	Ck().return_to			= back;
	m_text_return			= u32(-1);
	StartReset				(u32(-1), true);
}

// A change of tas_grenade_stable while the session stands in Edit, plays or simulates (AdvPlan; design 2026-12-09-tas-grenade-stable,
// S12 (a)), carried out as AdvApplyMode carries out a switch of the mode: the run is stopped, the kept live run goes and the
// verification is NEVER, all checkpoints are dropped (the boot drops them), an advanced world is left, and the path is
// simulated anew from a reload, the playhead returned after the horizon. The reboot's takeover records the path anew
// (ResetRun notes the new value) and its autostart point captures start_env again (CaptureStartWorld). A refused reload
// (the save is gone) leaves the user's switch as typed and the path as it is; the refused value is remembered.
void CSession::EnvApplyGrenadeStable()
{
	const int value			= g_tas_grenade_stable ? 1 : 0;
	const u32 back			= UserPlayhead();	// before the stop: a seek under way returns to its target
	if (m_state == eStatePlaying || m_state == eStateSimulating)
		StopRun				();
	if (!SaveForReload())
	{
		m_env_refused		= value;
		Msg					("%s tas_grenade_stable %d: the save cannot be loaded, the path keeps the other value", c_log_prefix, value);
		FlushLog			();
		Changed				();
		return;
	}
	EnvDropLive				();
	if (s_adv.epoch)
	{
		AdvLeave			(back, "tas_grenade_stable changed");
		return;
	}
	Msg						("%s tas_grenade_stable %d: the path is simulated anew from a reload", c_log_prefix, value);
	FlushLog				();
	// The advance's run fields as AdvApplyMode clears them; no rejudge: the kept live run is gone.
	s_adv.advancing			= false;
	s_adv.target_token		= -1;
	s_adv.target_tick		= u32(-1);
	s_adv.freeze_due		= false;
	CkDropFrom				(0);
	Ck().return_to			= back;
	m_text_return			= u32(-1);
	StartReset				(u32(-1), true);
}

// TakeOver, first, of a boot that would keep the path (S12 (c)): the value changed where no Edit frame saw it (during a live
// run or a boot). The boot records the path anew, as it does for a text that joins a boot under way (the Booting branch of
// ApplyTimeRequests): the playhead to return to is noted, an advanced world is left (its takeover then runs frozen), the kept
// live run goes. TakeOver's own branch of a changed text then calls ResetRun, which notes the value and clears the live blasts.
void CSession::EnvTakeOverGrenadeStable()
{
	const u32 user			= m_target != u32(-1) ? m_target : UserPlayhead();
	if (m_text_return == u32(-1) && Ck().return_to == u32(-1))
		m_text_return		= user;
	m_text_changed			= true;
	m_target				= u32(-1);
	m_return_to				= u32(-1);
	m_extend				= false;
	m_after_difference		= false;
	if (s_adv.epoch)
		AdvLeaveState		("tas_grenade_stable changed");
	EnvDropLive				();
	Msg						("%s tas_grenade_stable %d: the path is recorded anew by this reload", c_log_prefix, g_tas_grenade_stable ? 1 : 0);
	FlushLog				();
}

bool CSession::EnvGrenadeStableDiffers() const
{
	return (m_env_grenade_stable ? 1 : 0) != (g_tas_grenade_stable ? 1 : 0);
}

// The kept live run was made with the other value of tas_grenade_stable: it goes and the verification is NEVER, as a text
// change does it (ApplyTimeRequests). m_live_ended is not touched: every caller stands where no live run is ending (Edit, play,
// a simulation, FinishLive after it put the flag back, a prediction boot's takeover).
void CSession::EnvDropLive()
{
	m_live.Clear			();
	ClearLiveThrows			();
	m_live_valid			= false;
	m_status.verify			= eVerifyNever;
	m_status.verify_tick	= u32(-1);
	m_status.verify_reason[0]	= 0;
	Changed					();
}

void CSession::AdvSessionReset()
{
	clear					(s_adv, false);
}

// ---------------------------------------------------------------------------------------------
// The run.

// The takeover of a run from a reload: the world stays live in an advance, in an advanced world up to its
// epoch tick, and in the live prediction.
bool CSession::AdvTakeOverLive()
{
	s_adv.freeze_due		= false;
	s_adv.changer.clear		();
	s_adv.live_run			= s_adv.live_runs || s_adv.advancing || s_adv.epoch > 0;
	return s_adv.live_run;
}

// After every tick of a run whose world is live (CkAfterTick, first): its end is decided here and
// carried out by AdvPlan, on the next frame; the batch ends on this boundary (CkSliceMs, and in play the
// tick due). A level changer the live world met ends the run at once.
bool CSession::AdvAfterTick()
{
	if (!s_adv.live_run || TasEdWorldFrozen() || !m_cursor)
		return false;
	if (!s_adv.changer.empty())
	{
		std::string			reason;
		reason.swap			(s_adv.changer);
		FinishRun			(eHorizonStall, m_cursor - 1, reason);
		return true;
	}
	if (s_adv.freeze_due || s_adv.live_runs)
		return false;
	bool end				= false;
	if (s_adv.advancing)
	{
		const int token		= s_adv.target_token;
		if (token >= 0 && token < (int)m_token_resolve.size() && m_token_resolve[token] >= 0)
			end				= true;
		if (s_adv.target_tick != u32(-1) && m_cursor >= s_adv.target_tick)
			end				= true;
	}
	else if (s_adv.epoch && m_cursor >= s_adv.epoch)
		end					= true;
	if (!end)
		return false;
	s_adv.freeze_due		= true;
	s_adv.freeze_tick		= m_cursor;
	if (m_state == eStatePlaying)
		m_play_due_ms		= 0.f;
	return false;
}

bool CSession::AdvFreezeDue() const
{
	return s_adv.freeze_due;
}

// First in PlanFrame after the session's open and close: the freeze of a live part that ended, a pause
// that stops an advance's live part, and an advance that waits for the session to stand in Edit.
void CSession::AdvPlan()
{
	if (m_state == eStateIdle)
		return;
	if (s_adv.freeze_due)
	{
		s_adv.freeze_due	= false;
		const bool frozen_state	= m_state == eStateEdit || m_state == eStateSimulating || m_state == eStatePlaying;
		if (frozen_state && m_cursor == s_adv.freeze_tick && !TasEdWorldFrozen())
			AdvFreeze		();
		else
		{
			Msg				("%s the freeze at tick %u is dropped: the world stands at tick %u", c_log_prefix, s_adv.freeze_tick, m_cursor);
			FlushLog		();
		}
	}
	if (m_req_pause && s_adv.advancing && s_adv.live_run && !TasEdWorldFrozen() && m_state == eStateSimulating && m_cursor)
	{
		m_req_pause			= false;
		Msg					("%s advance stopped by request at tick %u", c_log_prefix, m_cursor);
		FlushLog			();
		AdvFreeze			();
	}
	// A change of tas_grenade_stable (S12 (a)): the same points and the same conditions as the switch of the mode below.
	if (EnvGrenadeStableDiffers() && (g_tas_grenade_stable ? 1 : 0) != m_env_refused
		&& (m_state == eStateEdit || m_state == eStatePlaying || m_state == eStateSimulating) && !m_selftest && !Ck().selftest)
	{
		EnvApplyGrenadeStable	();
		return;
	}
	// The switch does not wait out a run whose result its reload throws away (minor finding of the
	// re-review); it waits for a boot, a live run and a self-test between its steps.
	if (s_adv.live_prediction != s_adv.live_runs && (m_state == eStateEdit || m_state == eStatePlaying || m_state == eStateSimulating)
		&& !m_selftest && !Ck().selftest)
	{
		AdvApplyMode		();
		return;
	}
	if (s_adv.req && m_state == eStateEdit && !m_req_text && !m_req_seek && !m_req_reset && !m_req_play && !m_req_live && !ModelPending())
	{
		s_adv.req			= false;
		AdvStart			();
	}
}

// The wait token of node (numbered as the dump numbers it) in the current text; FALSE with an error line
// when the text has no such node or the node has no wait token (minor finding of the review).
bool CSession::AdvNodeToken(int node, int& out_token) const
{
	out_token				= -1;
	if (node <= 0 || (u32)node > NodeCount())
	{
		Msg					("%s error: advance: there is no node %d (the script has %u)", c_log_prefix, node, NodeCount());
		FlushLog			();
		return false;
	}
	out_token				= NodeToken((u32)node - 1);
	if (out_token < 0)
	{
		Msg					("%s error: advance: node %d has no wait to resolve", c_log_prefix, node);
		FlushLog			();
		return false;
	}
	return true;
}

void CSession::AdvStart()
{
	if (s_adv.live_prediction)
	{
		Msg					("%s error: advance: the prediction is live, there is no frozen world to advance", c_log_prefix);
		FlushLog			();
		CkToast				("The prediction is live: there is no frozen world to advance", 2);
		return;
	}
	int token				= -1;
	if (s_adv.req_node > 0 && !AdvNodeToken(s_adv.req_node, token))
		return;
	if (!SaveForReload())
		return;
	if (s_adv.req_node > 0)	Msg("%s advance to node %d", c_log_prefix, s_adv.req_node);
	else					Msg("%s advance to tick %u", c_log_prefix, s_adv.req_tick);
	FlushLog				();
	s_adv.advancing			= true;
	s_adv.run_node			= s_adv.req_node;
	s_adv.target_token		= token;
	s_adv.target_tick		= s_adv.req_node > 0 ? u32(-1) : s_adv.req_tick;
	s_adv.epoch				= 0;
	s_adv.epoch_ip			= 0;
	s_adv.rejudge			= true;
	Ck().return_to			= u32(-1);
	m_text_return			= u32(-1);
	// The path is recorded anew: its samples up to the epoch are the live world's.
	StartReset				(u32(-1), true);
}

// The world stands at the epoch tick (m_cursor) with the live part's tick counted (CheckHorizon ran on
// its boundary, or the run stopped there): frozen, the frozen stop list from where the program stands,
// the epoch checkpoint captured and restored at once.
void CSession::AdvFreeze()
{
	const u32 tick			= m_cursor;
	const bool advance		= s_adv.advancing;
	// The grenades the live part threw are gone for real; the frozen world counts its own from the epoch on
	// (design 2026-11-27-tas-fire-zoom-prediction, 3.3), and the epoch checkpoint captures it so.
	TasEdWorldResetUsedGrenades	();
	// The physics glue of the frozen part starts from the live part's world (design 2026-11-27-tas-physics-prediction,
	// 4.1, 4.5): the awake joinable shells join, a projectile the live part threw among them.
	TasEdPhysFreezeBegin	(false);	// not a prediction start: the live part ran at another pace (design 2026-12-11-tas-cnpp-pipe-climb, A3)
	TasEdWorldSetFrozen		(true);
	TasFrozenWindowsAdvance	();		// the frozen game cursor goes on from the live part's (TasFrozenWindows.cpp)
	// A grenade the live part threw and has not used up yet (its throw's end still runs) counts as used from the
	// epoch on, or the frozen throw's end would show it again uncounted (TasEdWorldFreezeCountThrown). It needs
	// the frozen world (TasEdWorldGrenadeUsed counts only there), so it follows the freeze.
	TasEdWorldFreezeCountThrown	();
	s_adv.advancing			= false;
	s_adv.live_run			= false;
	s_adv.epoch				= tick;
	s_adv.epoch_ip			= m_tick_valid ? m_tick.ip : 0;
	AdvSetBreakCell			();
	SCheckpoints& ck		= Ck();
	string128				why;
	if (!ck.enabled)
		Msg					("%s the epoch checkpoint is not taken: checkpoints are off", c_log_prefix);
	else if (!StateCanCapture(why))
		Msg					("%s the epoch checkpoint is refused at tick %u: %s", c_log_prefix, tick, why);
	else
	{
		CkDropFrom			(tick);
		CkCapture			(false);
		ck.fresh			= 0;			// captured on a frame boundary with the tick before counted: nothing to complete (CkFresh)
		int index			= -1;
		for (size_t i = 0; i < ck.list.size(); ++i)
			if (ck.list[i]->tick == tick)
				index		= (int)i;
		string128			error;
		if (index < 0)
			Msg				("%s the epoch checkpoint at tick %u was not stored", c_log_prefix, tick);
		else if (!StateRestore(ck.list[index]->blob, error))
		{
			Msg				("%s the epoch checkpoint at tick %u does not restore: %s", c_log_prefix, tick, error);
			CkDropFrom		(tick);
		}
		else
		{
			ck.counted_prediction	= u32(-1);	// a new prediction begins (CkRestore does the same)
			ClearItemNotes		();
			TASEdSwapProgram	(m_program);	// the execution state holds no program
			AdvSetBreakCell		();
		}
	}
	SimRandomSeed			();
	Msg						("%s advanced: the world is frozen again at tick %u", c_log_prefix, tick);
	FlushLog				();
	// After the horizon of the advance's own run the playhead returns to the epoch.
	if (advance && m_state == eStateSimulating)
		ck.return_to		= tick;
	Changed					();
}

// The frozen stop list of an advanced world starts at the cell the program stood at on the epoch: the
// items before it ran in the live world (core/TasEdHorizon.h).
void CSession::AdvSetBreakCell()
{
	if (!s_adv.epoch || !m_program)
		return;
	SetBreakCell			(false, s_adv.epoch_ip);
}

// A level changer while a run's world is live (OnLevelChangeRequested): nothing is sent; the run ends on
// the next boundary, as a live run does.
void CSession::AdvOnLevelChange(LPCSTR name)
{
	if (!s_adv.live_run || TasEdWorldFrozen() || (m_state != eStateSimulating && m_state != eStatePlaying) || !s_adv.changer.empty())
		return;
	string256				reason;
	sprintf_s				(reason, sizeof(reason), "level changer '%s' at tick %u", name, m_cursor ? m_cursor - 1 : 0);
	s_adv.changer			= reason;
}

// CkAfterHorizon, first: a run that ended with the world live. The live prediction says so; an advance
// that ended before its target is frozen where it ended. A path recorded anew judges the kept live run.
void CSession::AdvAfterHorizon()
{
	if (s_adv.live_run && !TasEdWorldFrozen())
	{
		if (s_adv.live_runs)
		{
			Msg				("%s live ended: %s ticks=%u (live prediction)", c_log_prefix,
							 m_status.horizon == eHorizonEnd ? "script finished" : m_status.reason, (u32)m_path.Size());
			FlushLog		();
		}
		else if (s_adv.advancing)
		{
			Msg				("%s advance: the run ended at its horizon before its target", c_log_prefix);
			FlushLog		();
			s_adv.freeze_due	= true;
			s_adv.freeze_tick	= m_cursor;
		}
		else if (s_adv.epoch && m_cursor < s_adv.epoch)
		{
			// A reload of an advanced world whose live part ended before the epoch (a death, a level changer,
			// the live break cell, the work-range end): the world stands live before it, and the whole path
			// is the live world's. The old epoch goes, and the world is frozen where the live part ended, as
			// an advance that ended before its target is: no live, unfrozen world stands in Edit under the
			// frozen prediction, and a work range that grows runs it frozen (plan 1 Task 16, additions 3).
			Msg				("%s the epoch tick %u is dropped: the live part ended at tick %u, before it; the world is frozen there", c_log_prefix, s_adv.epoch, m_cursor);
			FlushLog		();
			s_adv.freeze_due	= true;
			s_adv.freeze_tick	= m_cursor;
			Changed			();
		}
	}
	if (s_adv.rejudge)
	{
		s_adv.rejudge		= false;
		if (m_live_valid && m_live.Size())
			CompareLive		();
	}
}

// ---------------------------------------------------------------------------------------------
// The advanced world.

// The checkpoint a seek or a re-simulation restores in an advanced world: the policy of the start
// (PickCheckpoint) with the epoch checkpoint as checkpoint 0; -1 before the epoch tick.
int CSession::AdvCheckpointIndex(u32 tick) const
{
	const SCheckpoints& ck	= Ck();
	std::vector<unsigned>	ticks;
	std::vector<int>		index;
	for (size_t i = 0; i < ck.list.size(); ++i)
		if (ck.list[i]->tick >= s_adv.epoch)
		{
			ticks.push_back	(ck.list[i]->tick - s_adv.epoch);
			index.push_back	((int)i);
		}
	if (ticks.empty() || tick < s_adv.epoch)
		return -1;
	const int k				= PickCheckpoint(ticks, tick - s_adv.epoch);
	return k < 0 ? -1 : index[k];
}

bool CSession::AdvSeekLeaves(u32 tick)
{
	if (!s_adv.epoch || tick >= s_adv.epoch)
		return false;
	string128				why;
	sprintf_s				(why, sizeof(why), "a seek to tick %u, before the epoch tick %u", tick, s_adv.epoch);
	AdvLeave				(tick, why);
	return true;
}

// A new text (m_text) whose changed tick lies before the epoch: the live part would have to run another
// program. Ck().return_to holds the playhead to return to (CkText).
bool CSession::AdvTextLeaves()
{
	if (!s_adv.epoch)
		return false;
	string128				why;
	if (!AdvTextBeforeEpoch(why))
		return false;
	AdvLeave				(u32(-1), why);
	return true;
}

// Whether the new text (m_text) changes the program before the epoch tick: its changed tick against the
// program the path was recorded with (m_program, CkTextChanged) lies before it, or it has none. why: the
// reason of the leave.
bool CSession::AdvTextBeforeEpoch(string128& why) const
{
	u32 changed				= UINT_MAX;
	if (m_program && m_path.Size())
	{
		LPCSTR file_name	= strrchr(m_info.script_path, '\\');
		file_name			= file_name ? file_name + 1 : m_info.script_path;
		const TASProgramId next	= TASEdCompileText(m_text.data(), (u32)m_text.size(), file_name);
		if (next)
		{
			changed			= CkTextChanged(next);
			TASEdReleaseProgram	(next);
		}
	}
	if (changed != UINT_MAX && changed >= s_adv.epoch)
		return false;
	if (changed == UINT_MAX)	sprintf_s(why, sizeof(why), "an edit without a changed tick, the epoch tick %u", s_adv.epoch);
	else						sprintf_s(why, sizeof(why), "an edit at tick %u, before the epoch tick %u", changed, s_adv.epoch);
	return true;
}

// A text at or after the epoch tick that no checkpoint serves (CkText: checkpoints off, a re-run or a
// text a boot still carries, no checkpoint for the tick, a restore that failed): its reload would run the
// world live up to the epoch, a live run started by an edit, which spec W7 rules out. The advanced world
// is left instead (minor finding of the review); Ck().return_to holds the playhead (CkText).
bool CSession::AdvTextByReloadLeaves()
{
	if (!s_adv.epoch)
		return false;
	string128				why;
	sprintf_s				(why, sizeof(why), "an edit no checkpoint serves, the epoch tick %u", s_adv.epoch);
	AdvLeave				(u32(-1), why);
	return true;
}

// A text that joins a boot under way (ApplyTimeRequests: the boot's takeover compiles it). The run of an
// advance looks for the wait of its node in the new text. In an advanced world the boot would run the new
// program live up to the epoch tick: an edit before it leaves (spec W7, review finding 2), and the boot
// under way, which records the path anew for the text, is the leave's reload; its takeover runs frozen.
void CSession::AdvBootText()
{
	if (s_adv.advancing && s_adv.run_node > 0)
	{
		int token			= -1;
		if (AdvNodeToken(s_adv.run_node, token))
			s_adv.target_token	= token;
		else
		{
			Msg				("%s advance dropped: the new text has no wait for node %d", c_log_prefix, s_adv.run_node);
			FlushLog		();
			s_adv.advancing	= false;
			s_adv.target_token	= -1;
		}
	}
	if (!s_adv.epoch)
		return;
	string128				why;
	if (!AdvTextBeforeEpoch(why))
		return;
	AdvLeaveState			(why);
}

bool CSession::AdvRuleLeaves(u32 return_tick)
{
	if (!s_adv.epoch)
		return false;
	AdvLeave				(return_tick, "the rules of a restored world carry the request out by a reload");
	return true;
}

// Back to the frozen world of the start: epoch 0, the path predicted anew from a reload (its samples
// before the old epoch were the live world's), the playhead returned to return_tick after the horizon.
void CSession::AdvLeave(u32 return_tick, LPCSTR why)
{
	if (!SaveForReload())
		return;
	AdvLeaveState			(why);
	SCheckpoints& ck		= Ck();
	if (return_tick != u32(-1))
		ck.return_to		= return_tick;
	m_text_return			= u32(-1);
	StartReset				(u32(-1), true);
}

// What a leave is, for AdvLeave and for a text that joins a boot under way (AdvBootText): the line, the
// advanced state cleared (the mode kept), the kept live run judged again at the next horizon, the suspicion
// of R4 ended undecided, and the change told after the epoch went (minor finding of the re-review).
void CSession::AdvLeaveState(LPCSTR why)
{
	Msg						("%s the advanced world was left: %s", c_log_prefix, why);
	FlushLog				();
	clear					(s_adv, true);
	s_adv.rejudge			= true;
	CkSuspicionUndecided	("the advanced world was left");
	Ck().suspect_boot		= false;
	Changed					();
}

// The mode the runs from a reload use (CkSeekIndex, CkTextGate): it follows the mode asked for at the
// switch's reload (AdvApplyMode).
bool CSession::AdvLiveRuns() const
{
	return s_adv.live_runs;
}

}
