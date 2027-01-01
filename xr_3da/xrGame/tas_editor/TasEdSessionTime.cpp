#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdCheckpoints.h"
#include "TasEdWorld.h"
#include "TasEdPhysics.h"
#include "TasEdProjects.h"
#include "../MainMenu.h"
#include "../ui/UIGameTutorial.h"
#include "../level_changer.h"
#include "core/TasEdScriptText.h"
#include "../../TASReplayer.h"
#include "../../Strafebot.h"
#include "../../TASLockstep.h"

// Time control of a session by reload (spec 7.8, 11.5, amendments F4, F12, K10, X10): reset, seek,
// step, play, pause, the work-range end and a change of the script text. Everything a user does in
// time is done by the slow but certain mechanism: the save is loaded again and the program runs
// again from its start, every re-run sample compared with the recorded one.

extern xr_vector<CLevelChanger*>	g_lchangers;		// level.cpp / level_changer.cpp: every level changer of the level
extern CUISequencer*			g_tutorial;		// game_sv_base_script.cpp: the running tutorial or cutscene sequence
extern float					g_tas_editor_verify_blast_pos;		// TasEdConsole.cpp: Verify within blast spread (N18)
extern float					g_tas_editor_verify_blast_vel;
extern int						g_tas_editor_verify_blast_ticks;
extern BOOL						g_tas_grenade_stable;				// console_commands.cpp (design 2026-12-09-tas-grenade-stable, S1)

namespace tased {

namespace {
	const char* const	c_log_prefix		= "[tas_editor]";
	const float			c_play_due_max_ms	= 250.f;	// play does not catch up on more than this after a slow frame
	const char* const	c_limit_reason		= "work range ends here";
	const char* const	c_text_changed_live_reason	= "the text changed during the live run";
	const float			c_live_slice_ms		= 6.f;		// real time of one frame's batch of live ticks in the fast pace
	const int			c_notice_window		= 50;		// ticks before a difference whose notices the status names

	// The notices are named once, by the front end (NoticeName, core/TasEdPath.h): one name per bit of
	// ETasEdNotice (TasEdWorld.h), in the order of the bits; the last bit is eNoticeBlastHit (bit 31, design
	// 2026-12-08-tas-grenade-prediction, N12).
	typedef char		c_notice_names_count_check[(1u << (kNoticeBits - 1)) == (u32)eNoticeBlastHit ? 1 : -1];
	typedef char		c_zone_strike_bit_check[(unsigned)eNoticeZoneStrike == kNoticeZoneStrike ? 1 : -1];
	typedef char		c_blast_bit_check[(unsigned)eNoticeBlast == kNoticeBlast && (u32)eNoticeBlastHit == kNoticeBlastHit ? 1 : -1];

	const char* pace_name(int pace)
	{
		return pace == 1 ? "pass" : (pace == 2 ? "fast" : "realtime");
	}
}

void CSession::RequestLive(int pace)
{
	m_req_live			= true;
	m_req_live_pace		= (pace < 0 || pace > 2) ? 0 : pace;
}

bool CSession::WithdrawLive()
{
	const bool queued	= m_req_live;
	m_req_live			= false;
	return queued;
}

void CSession::SetPerturb(u32 tick, bool every)
{
	m_perturb_tick		= tick;
	m_perturb_every		= every;
	m_perturb_count		= 0;
}

// ---------------------------------------------------------------------------------------------
// Requests. They are applied by PlanFrame, on a tick boundary.

void CSession::RequestSetText(const std::string& file_bytes)
{
	m_req_text			= true;
	m_req_text_bytes	= file_bytes;
}

void CSession::RequestSeek(u32 tick)
{
	m_req_seek			= true;
	m_req_seek_tick		= tick;
}

void CSession::RequestStep(int ticks)
{
	// From the user's tick (a waiting seek, a seek run's target), not from the front of a run (C-M7).
	const int count		= (int)m_path.Size();
	int tick			= (int)UserPlayhead() + ticks;
	if (tick >= count)	tick = count - 1;
	if (tick < 0)		tick = 0;
	RequestSeek			((u32)tick);
}

void CSession::RequestPlay(float speed)
{
	m_req_play			= true;
	m_req_play_speed	= speed < 0.f ? 0.f : speed;
}

void CSession::RequestPause()
{
	m_req_pause			= true;
}

// The speed chip (fix round 2 of Task 14, S5-01): the pace is stored at once and nothing starts; the
// next play takes it (the front end plays at the model's PlaySpeed), and play under way goes on at it.
void CSession::SetPlaySpeed(float speed)
{
	m_play_speed		= speed < 0.f ? 0.f : speed;
	if (m_req_play)
		m_req_play_speed	= m_play_speed;
	Msg					("%s play speed %.3f", c_log_prefix, m_play_speed);
	FlushLog			();
}

void CSession::RequestReset()
{
	m_req_reset			= true;
}

void CSession::RequestSetLimit(u32 tick)
{
	m_req_limit			= true;
	m_req_limit_tick	= tick;
}

// The tokens of the text, as the replayer splits them: their texts and the wait tokens (the nodes).
void CSession::ApplyTextTokens(const std::string& text)
{
	const std::string base			= ScriptFileName(m_info.script_path);
	tasg::SParsedFile				parsed;
	tasg::ParseScriptText			(text, ScriptBaseName(m_info.script_path), parsed);
	tasg::SProgram					program;
	std::vector<tasg::STokenInfo>	tokens;
	std::vector<tasg::SDiagnostic>	diagnostics;
	tasg::CompileTokens				(parsed.event_source, base, 0, program, 0, &tokens, &diagnostics);
	// The chain warning (ruling S-63): each text once since the project opened; it changes nothing else.
	bool logged						= false;
	for (size_t i = 0; i < diagnostics.size(); ++i)
	{
		const std::string& line		= diagnostics[i].text;
		if (line.compare(0, 9, "warning: ") != 0 || std::find(m_logged_warnings.begin(), m_logged_warnings.end(), line) != m_logged_warnings.end())
			continue;
		m_logged_warnings.push_back	(line);
		Msg							("%s %s", c_log_prefix, line.c_str());
		logged						= true;
	}
	if (logged)
		FlushLog					();
	m_token_text.clear				();
	m_node_token.clear				();
	m_node_text.clear				();
	for (size_t i = 0; i < tokens.size(); ++i)
	{
		m_token_text.push_back		(tokens[i].text);
		if (tokens[i].kind == tasg::eTokWait)
		{
			m_node_token.push_back	((int)i);
			m_node_text.push_back	(tokens[i].text);
		}
	}
	m_token_tick.assign				(m_token_text.size(), -1);
	m_token_resolve.assign			(m_token_text.size(), -1);
	m_token_wait_cell.assign		(m_token_text.size(), -1);
}

void CSession::ApplyTimeRequests()
{
	// A text: compiled at once; a newer text replaces one that is still booting or simulating. A live run
	// under way ends at once, and the text joins the reload of that end (EndLiveForText, C-M8).
	if (m_req_text && m_state != eStateIdle && m_state != eStateClosing && !CkHoldText())
	{
		m_req_text					= false;
		if (m_state == eStateLive || m_state == eStateLiveBoot)
			EndLiveForText			();
		std::string bytes;
		bytes.swap					(m_req_text_bytes);
		LPCSTR file_name			= strrchr(m_info.script_path, '\\');
		file_name					= file_name ? file_name + 1 : m_info.script_path;
		const TASProgramId probe	= TASEdCompileText(bytes.data(), (u32)bytes.size(), file_name);
		if (!probe)
		{
			LPCSTR reason			= c_refused_text_reason;
			m_text_refused			= true;
			m_status.status			= eStatusStale;
			strcpy_s				(m_status.reason, sizeof(m_status.reason), reason);
			Changed					();
			Msg						("%s error: the text does not compile: %s", c_log_prefix, reason);
			FlushLog				();
		}
		else
		{
			TASEdReleaseProgram		(probe);
			m_text_refused			= false;
			m_text					= bytes;
			ApplyTextTokens			(m_text);
			// The last live run belongs to the old text (spec X3).
			m_live.Clear			();
			ClearLiveThrows			();
			m_live_valid			= false;
			m_live_ended			= false;
			FindAlsoAutostarts		();
			m_status.verify			= eVerifyNever;
			m_status.verify_tick	= u32(-1);
			m_status.verify_reason[0]	= 0;
			m_status.status			= eStatusSimulating;
			// The samples belong to the old text from here on (SimulatedTo is 0): a new path revision,
			// so that a front end that keeps per-text caches by it rebuilds them.
			++m_path_revision;
			Changed					();
			Msg						("%s text bytes=%u", c_log_prefix, (u32)m_text.size());
			FlushLog				();
			// A text that goes by reload runs to the horizon and returns nowhere: the user's playhead
			// before it is noted, the front end shows it during the run, and after the horizon the
			// playhead stays there with the actor elsewhere (ContinueAfterHorizon; fix round 3 of
			// plan 2 Task 14). A text by checkpoint notes its return itself (CkText). One of the two owns
			// the tick (Task 18 of plan 2): this one is noted only while the checkpoint layer has none,
			// and the checkpoint layer notes none while this one is set (CkText, CkPlan,
			// CkPredictionDiffers), so the horizon cannot land on another tick than the one shown.
			const u32 user			= UserPlayhead();
			if (m_state == eStateBooting)
			{
				// The program is compiled from Text() at the takeover: this boot runs the new text.
				if (m_text_return == u32(-1) && Ck().return_to == u32(-1))
					m_text_return	= user;
				m_text_changed		= true;
				m_target			= u32(-1);
				m_return_to			= u32(-1);
				m_extend			= false;
				AdvBootText			();		// an advance's node, an edit before an advanced world's epoch (TasEdAdvance.cpp)
			}
			else if (!CkText())
			{
				if (m_text_return == u32(-1) && Ck().return_to == u32(-1))
					m_text_return	= user;
				StartReset			(u32(-1), true);
				// Refused (the save is gone): the samples belong to the old text all the same, and the next
				// reload that is not refused records the path of this one (C-M11).
				if (m_state != eStateBooting)
					m_text_changed	= true;
			}
			return;
		}
	}

	// The other requests wait until the session stands on a tick of the recorded path: in Edit, in
	// play, or in a run towards a target on the path.
	const bool settled	= m_state == eStateEdit || m_state == eStatePlaying
						|| (m_state == eStateSimulating && m_target != u32(-1) && !m_extend && m_return_to == u32(-1));
	if (!settled || !m_path.Size())
		return;
	if (m_req_pause)
	{
		m_req_pause		= false;
		if (m_state == eStatePlaying)
		{
			StopRun		();
			Msg			("%s play paused ticks=%u wall_ms=%u", c_log_prefix, m_playhead - m_play_from, (u32)(m_play_wall.GetElapsed_sec() * 1000.f));
			FlushLog	();
		}
	}
	if (m_req_limit)
	{
		m_req_limit		= false;
		m_limit			= m_req_limit_tick;
		if (m_limit == u32(-1))	Msg("%s limit off", c_log_prefix);
		else					Msg("%s limit %u", c_log_prefix, m_limit);
		FlushLog		();
		// The new end holds at once (a play or a run towards a tick under way stops at it); whether the
		// path must grow is decided below, as soon as the session stands in Edit (C-I1 of the whole-branch
		// review: a request taken during play or a seek was forgotten when that run ended).
		m_limit_moved	= true;
	}
	if (m_limit_moved && m_state == eStateEdit)
	{
		m_limit_moved	= false;
		const u32 end	= (u32)m_path.Size() - 1;
		if (m_status.horizon == eHorizonLimit && !xr_strcmp(m_status.reason, c_limit_reason)
			&& (m_limit == u32(-1) || m_limit > m_status.tick))
		{
			// The work range grew: the simulation goes on from the last simulated tick. The samples the
			// work-range end kept beyond it (FinishRun) are compared like those of any re-run, up to the
			// end of the path; the run then goes on to its horizon.
			m_status.status		= eStatusSimulating;
			m_status.horizon	= eHorizonNone;
			m_status.reason[0]	= 0;
			// A verification holds for the samples it compared: the path grows beyond them, so it says
			// nothing until the kept live run is judged again against the longer path, at this run's
			// horizon (FinishRun). A difference stays where it was found.
			if (VerifiesCurrentScript(m_status.verify))
			{
				m_status.verify		= eVerifyNever;
				m_status.verify_tick	= u32(-1);
				m_status.verify_reason[0]	= 0;
				m_rejudge_due		= true;
				Msg					("%s verify=NEVER until the horizon: the path grows from tick %u", c_log_prefix, end);
				FlushLog			();
			}
			// The playhead returns to the user's tick after the growth's horizon, as after any re-simulation
			// (CkAfterHorizon; lazily where only a reload reaches it), and shows it during the run
			// (UserPlayhead) (Task 18 of plan 2, fix round 1, C-I2); none while the reload path owns the
			// return (m_text_return).
			if (!m_selftest && !Ck().selftest && Ck().return_to == u32(-1) && m_text_return == u32(-1))
				Ck().return_to	= UserPlayhead();
			// The world stands at the playhead, or one past it after the horizon, or where the run ended
			// while the playhead waits for a return only a reload reaches (CkAfterHorizon).
			if (m_cursor == m_playhead || m_cursor == m_playhead + 1 || m_cursor == m_status.tick + 1)
			{
				CkPlainRun	();					// not from a restore: no check or seek of a run before applies (minor 9)
				if (m_cursor < m_path.Size())
				{
					m_rerun		= true;
					m_extend	= true;
					RunTo		(end, eStateSimulating);
				}
				else
					RunTo		(u32(-1), eStateSimulating);
			}
			else
			{
				m_extend		= true;
				StartReset		(end, false);
				if (m_state != eStateBooting)
					m_extend	= false;     // refused (the save is gone): no later run is turned into this one (C-M11)
			}
			return;
		}
	}
	if (m_req_reset)
	{
		m_req_reset		= false;
		// A run towards a tick reloads to that tick, the user's, not to the tick the run had reached (C-M6).
		const u32 to	= m_state == eStateSimulating ? UserPlayhead() : m_playhead;
		if (m_state != eStateEdit)
			StopRun		();
		StartReset		(to, false);
		return;
	}
	if (m_req_seek)
	{
		m_req_seek		= false;
		// The user's seek wins over a return the checkpoint layer noted (CkAfterHorizon does the same
		// for a seek that waits at the horizon; Task 18 of plan 2, fix round 1).
		Ck().return_to	= u32(-1);
		if (m_state != eStateEdit)
			StopRun		();
		m_after_difference	= false;     // a seek that interrupts the return after a difference is a request of its own (C-M10)
		u32 tick		= m_req_seek_tick;
		if (tick >= m_path.Size())
			tick		= (u32)m_path.Size() - 1;
		Msg				("%s seeking to tick %u", c_log_prefix, tick);
		FlushLog		();
		if (AdvSeekLeaves(tick))
			return;							// before the epoch tick of an advanced world (TasEdAdvance.cpp)
		// Forward from where the actor stands, else from the start; nothing when the world stands there.
		if (tick > m_playhead && m_cursor == m_playhead)
		{
			CkPlainRun	();
			RunTo		(tick, eStateSimulating);
		}
		else if ((tick != m_playhead || m_cursor != m_playhead) && !CkSeek(tick))
			StartReset	(tick, false);
		return;
	}
	if (m_req_play)
	{
		// The actor stands elsewhere than the playhead (ActorAtPlayhead is FALSE): it goes there first, and
		// play starts when it stands there.
		if (m_state == eStateSimulating)
			return;
		if (m_state == eStateEdit && m_cursor != m_playhead && m_playhead + 1 < m_path.Size())
		{
			if (!CkSeek(m_playhead))
			{
				StartReset	(m_playhead, false);
				// Refused (the save is gone): the play request goes, so that it does not ask again on every frame (C-M5).
				if (m_state != eStateBooting)
					m_req_play	= false;
			}
			return;
		}
		m_req_play		= false;
		if (m_state != eStateEdit)
			StopRun		();
		if (m_playhead + 1 < m_path.Size() && m_cursor == m_playhead)
		{
			m_play_speed	= m_req_play_speed;
			m_play_due_ms	= 0.f;
			m_play_clock.Start();
			m_play_wall.Start();
			m_play_from		= m_playhead;
			Msg				("%s playing from tick %u speed %.3f", c_log_prefix, m_playhead, m_play_speed);
			FlushLog		();
			CkPlainRun		();
			RunTo			((u32)m_path.Size() - 1, eStatePlaying);
		}
		return;
	}
	if (m_req_live)
	{
		m_req_live		= false;
		if (m_state != eStateEdit)
			StopRun		();
		StartLive		(m_req_live_pace);
		return;
	}
	if (m_state == eStatePlaying && m_play_speed > 0.f)
	{
		// The wall-clock accumulator: real time since the last frame, times the speed.
		m_play_due_ms	+= m_play_clock.GetElapsed_sec() * 1000.f * m_play_speed;
		m_play_clock.Start();
		if (m_play_due_ms > c_play_due_max_ms)
			m_play_due_ms	= c_play_due_max_ms;
	}
}

// ---------------------------------------------------------------------------------------------
// Runs.

// Reset by reload (spec 7.8, F12): on a tick boundary the replayer stops, the world stays frozen, the
// attached save is loaded again by the engine's own Game:QuickLoad on the hold frame, the world is
// unfrozen at the first loading title, the frames up to the autostart point are Pass frames, and the
// session takes the start over there (TakeOver).
void CSession::StartReset(u32 target, bool text_changed, bool after_difference)
{
	if (!SaveForReload())
		return;
	StopProgram				();
	m_target				= target;
	m_rerun					= true;
	// A text whose reload was refused before (ApplyTimeRequests) is still to be recorded: it stays changed.
	m_text_changed			= text_changed || m_text_changed;
	m_after_difference		= after_difference && !m_text_changed;
	m_armed					= false;
	if (m_text_changed)
	{
		m_return_to			= u32(-1);
		m_extend			= false;
	}
	StartBoot				(false);
}

// The autostart point of a reset: the program of Text() starts here, the world frozen, and runs to
// the target. With the text unchanged every sample is compared with the recorded one.
TASProgramId CSession::TakeOver()
{
	// A change of tas_grenade_stable that no Edit frame saw (typed, or a script's console cell, during a live run or a boot):
	// this boot records the path anew instead of comparing with it (design 2026-12-09-tas-grenade-stable, S12 (c); not in a
	// self-test, round 2 ruling 10). Before AdvTakeOverLive: an advanced world is left here.
	if (!m_text_changed && EnvGrenadeStableDiffers() && !m_selftest && !Ck().selftest)
		EnvTakeOverGrenadeStable	();
	g_tas_editor_quiet_load	= FALSE;
	// The frozen run owns the frame from here on; a precache that still counts (the early start) keeps
	// only its counter (TASEditorHost.h).
	g_tas_editor_owns_frame	= TRUE;
	if (Device.dwPrecacheFrame)
		TASEditorEndPrecacheVisuals	();
	m_rerun					= true;
	// An advance, an advanced world up to its epoch tick and the live prediction run with the world live
	// and the live stop list (TasEdAdvance.cpp).
	const bool live			= AdvTakeOverLive();
	// A new run for the live blasts (design 2026-12-09-tas-grenade-stable, A2); a run frozen from tick 0 has no live blast to
	// replay, so the records of the live world before go.
	++m_run_serial;
	if (!live)
		m_live_blasts.Clear	();
	if (!PrepareProgram(live))
	{
		Msg					("%s error: the replayer cannot compile '%s'", c_log_prefix, m_info.script_key);
		FlushLog			();
		Shutdown			();
		return TAS_PROGRAM_NOTHING;
	}
	if (m_text_changed)
	{
		TASTraceSnapshotHeader	(m_trace_header);
		ResetRun			();
		m_target			= u32(-1);
	}
	else
	{
		m_cursor			= 0;
		m_tick_valid		= false;
		m_program_running	= true;
		m_wait_since		= 0;
		m_wait_ip			= u32(-1);
		m_wait_kind			= -1;
		m_rest_ticks		= 0;
	}
	m_text_changed			= false;
	m_compare				= m_cursor < m_path.Size();
	m_held.held				= false;
	STasEdTickWorld			stale;
	TasEdWorldTakeTick		(stale);
	ClearItemNotes			();
	// The reload's world has used none of its grenades (design 2026-11-27-tas-fire-zoom-prediction, 3.3); a live part
	// uses them for real, and the freeze at its epoch counts from there (AdvFreeze).
	TasEdWorldResetUsedGrenades	();
	// The path's origin for the frozen shot and zoom seeds (OnAutostartPoint sets it at the same point of the first
	// boot). It is taken before a return to tick 0 puts this frame's clock back below: the next run's first tick
	// advances the clock to the value read here, the value the program's start reads in a takeover that runs on.
	TasEdWorldSetSeedOrigin	();
	// The physics glue of a frozen run starts from this world; a live run starts with it empty (design
	// 2026-11-27-tas-physics-prediction, 4.1, 4.3, 4.5).
	if (!live)
		TasEdPhysFreezeBegin	(true);	// a prediction start: every re-prediction after an edit or a live run (design 2026-12-11-tas-cnpp-pipe-climb, A3)
	else
		TasEdPhysReset			();
	TasEdWorldSetFrozen		(!live);
	if (m_target == 0 && m_path.Size())
	{
		// A return to tick 0: the world stands at the takeover point with no tick run. Nothing starts
		// here; the clock this frame advanced is put back and the rest of the frame is held, as a hold
		// frame (the session ends the hold in AfterTick). The next run arms the program's start for its
		// first tick (RunTo, spec R3).
		if (TASLockstepAdvancedThisFrame())
		{
			STASEdClock		clock;
			TASEditorClockSave	(clock);
			clock.tick		-= 1;
			clock.time_ms	-= Device.dwTimeDelta;
			// In an early start the takeover lies in the precache, whose countdown is per render: the
			// render of this frame counts it down once more, so that is given back too. The hold frames
			// after it do not count it down (device.cpp), and the next run's first tick finds the world,
			// the clock and the precache as this frame found them, as the first boot's takeover did.
			if (clock.precache_frames)
				clock.precache_frames	+= 1;
			TASEditorClockLoad	(clock);
			Device.fTimeDelta	= 0.f;
			Device.dwTimeDelta	= 0;
			TASLockstepSetAdvanced	(FALSE);
		}
		g_tas_editor_hold	= TRUE;
		m_hold_rest			= true;
		m_armed				= true;
		Msg					("%s re-run identical ticks=0", c_log_prefix);
		FlushLog			();
		m_rerun				= false;
		m_target			= u32(-1);
		m_after_difference	= false;
		m_state				= eStateEdit;
		m_playhead			= 0;
		// Checkpoint 0 where the start point can be captured (not in the early start mode). The clock of this
		// frame was put back above (or did not advance): the world stands as before the tick, and the capture
		// takes it as it is, not one tick earlier again (minor finding of fix round 1's re-review).
		CkStartPoint		(false);
		Changed				();
		return TAS_PROGRAM_NOTHING;
	}
	SimRandomSeed			();
	SelftestStartPoint		();
	CkStartPoint			();
	m_state					= eStateSimulating;
	Changed					();
	return m_program;
}

void CSession::RunTo(u32 target, ESessionState state)
{
	// From tick 0 the program starts on the first tick of this run.
	if (m_armed)
	{
		m_armed				= false;
		TASEdArmStart		(m_program);
	}
	m_target				= target;
	m_state					= state;
	m_compare				= m_cursor < m_path.Size();
	m_held.held				= false;		// a dispatch held by a run before this one is not this run's (HoldDispatch)
	Changed					();
}

// Stops the run on a tick boundary. A sample is recorded at the start of its tick's frame, before
// that tick moves the actor, so after m_cursor samples the world stands at tick m_cursor: that is the
// playhead. After a run that ended at its horizon the actor stands one tick beyond the last sample,
// and the playhead is the last sample.
void CSession::StopRun()
{
	m_state					= eStateEdit;
	m_playhead				= m_cursor < m_path.Size() ? m_cursor : (m_path.Size() ? (u32)m_path.Size() - 1 : 0);
	m_target				= u32(-1);
	Changed					();
}

bool CSession::TargetReached()
{
	if (m_target == u32(-1))
		return false;
	// The target is reached when the world stands at it (ticks 0 to target-1 have run), the last
	// sample of the path too.
	if (!m_path.Size())
		return false;
	const u32 stop			= m_target < m_path.Size() ? m_target : (u32)m_path.Size() - 1;
	if (m_cursor < stop)
		return false;
	m_after_difference		= false;
	if (m_rerun)
	{
		Msg					("%s re-run identical ticks=%u", c_log_prefix, m_cursor);
		FlushLog			();
		m_rerun				= false;
	}
	StopRun					();
	if (m_extend)
	{
		m_extend			= false;
		RunTo				(u32(-1), eStateSimulating);
	}
	return true;
}

// After the horizon: a re-run that left the recorded path goes back to the tick it was going to.
void CSession::ContinueAfterHorizon()
{
	m_rerun					= false;
	m_target				= u32(-1);
	m_extend				= false;
	const u32 back			= m_return_to;
	m_return_to				= u32(-1);
	// A text re-run by reload: the playhead stays at the user's tick from before it, the actor stands
	// at the path's end (ActorAtPlayhead is FALSE) until the next request moves it, as the first run of
	// the early start mode leaves it (TasEdCheckpoints.cpp). A seek the user asked for meanwhile wins.
	const u32 kept			= m_text_return;
	m_text_return			= u32(-1);
	if (kept != u32(-1) && Ck().return_to != u32(-1))
	{
		Msg					("%s error: the playhead's return was noted twice: tick %u by the reload path, tick %u by the checkpoints", c_log_prefix, kept, Ck().return_to);
		FlushLog			();
	}
	if (kept != u32(-1) && m_state == eStateEdit && m_path.Size() && !m_req_seek && Ck().return_to == u32(-1))
	{
		m_playhead			= kept < m_path.Size() ? kept : (u32)m_path.Size() - 1;
		Changed				();
		Msg					("%s playhead kept at tick %u after the re-run by reload", c_log_prefix, m_playhead);
		FlushLog			();
	}
	if (back != u32(-1) && m_cursor && back < m_cursor - 1)
		StartReset			(back, false, true);
}

// Drops the samples from index on and what was derived from them.
void CSession::TruncateFrom(u32 index)
{
	if (m_path.Size() > index)
		++m_path_revision;
	m_path.Truncate			(index);
	m_live_blasts.DropAfter	(index);		// the live blasts of the dropped samples (design 2026-12-09-tas-grenade-stable, A2)
	if (m_end_index >= index) ClearEndNotes();
	if (m_cursor > index)
		m_cursor			= index;
	for (size_t i = 0; i < m_token_tick.size(); ++i)
		if (m_token_tick[i] >= (int)index)
			m_token_tick[i]	= -1;
	for (size_t i = 0; i < m_token_resolve.size(); ++i)
		if (m_token_resolve[i] >= (int)index)
			m_token_resolve[i]	= -1;
	if (m_finish_index >= (int)index)
		m_finish_index		= -1;
	while (!m_bot_jumps.empty() && m_bot_jumps.back().index_start >= index)
		m_bot_jumps.pop_back();
	// The throws of the dropped samples and a stop request one of them made (design 2026-11-27-tas-fire-zoom-prediction, 5.1).
	TruncateThrows			(index);
	RederiveNotices			();
	Changed					();
}

float CSession::NextTickMs() const
{
	if (m_cursor && m_cursor < m_path.Size())
	{
		const u32 ms		= m_path.At(m_cursor).time_ms - m_path.At(m_cursor - 1).time_ms;
		if (ms)
			return (float)ms;
	}
	return 10.f;
}

bool CSession::TicksOffRealTime() const
{
	switch (m_state)
	{
	case eStateFirstRun:
	case eStateSimulating:	return true;
	case eStatePlaying:		return m_play_speed != 1.f;
	case eStateLive:		return m_live_pace == 2;
	default:				return false;
	}
}

bool CSession::PlayTickDue() const
{
	return m_play_speed <= 0.f || m_play_due_ms >= NextTickMs();
}

// ---------------------------------------------------------------------------------------------
// The live run (spec 7.7, 11.6, amendments F4, F14, R10, X3).

// Reset by reload; at the autostart point the program starts with the live break cell and the world
// stays live (TakeOverLive).
void CSession::StartLive(int pace)
{
	if (!SaveForReload())
	{
		// No live run is made: a save waiting for its verification learns it here (CSessionModel::FinishVerification).
		++m_live_refusals;
		return;
	}
	StopProgram					();
	m_live_pace					= pace;
	m_live_return				= m_playhead;
	m_live.Clear				();
	ClearLiveThrows				();
	m_live_valid				= false;
	m_live_finish				= -1;
	m_live_ended				= false;
	m_live_end_reason.clear		();
	m_rerun						= false;
	m_text_changed				= false;
	m_compare					= false;
	m_target					= u32(-1);
	m_return_to					= u32(-1);
	m_text_return				= u32(-1);
	m_extend					= false;
	m_after_difference			= false;
	m_armed						= false;
	m_live_end_kind				= eLiveEndScript;
	m_paused_frames				= 0;
	m_live_changer_tick			= u32(-1);
	m_live_reject_tick			= u32(-1);
	m_live_reject_stays			= false;
	Msg							("%s live %s", c_log_prefix, pace_name(pace));
	FlushLog					();
	StartBoot					(false);
	m_state						= eStateLiveBoot;
	Changed						();
}

TASProgramId CSession::TakeOverLive()
{
	g_tas_editor_quiet_load		= FALSE;
	if (!PrepareProgram(true))
	{
		Msg						("%s error: the replayer cannot compile '%s'", c_log_prefix, m_info.script_key);
		FlushLog				();
		Shutdown				();
		return TAS_PROGRAM_NOTHING;
	}
	STasEdTickWorld				stale;
	TasEdWorldTakeTick			(stale);
	ClearItemNotes				();
	// A live run freezes nothing, but its boot is a boot like the others: the origin of the frozen seeds is never
	// left from a boot before (OnAutostartPoint, TakeOver).
	TasEdWorldSetSeedOrigin		();
	// A live run starts with the physics glue empty and no ghost left (design 2026-11-27-tas-physics-prediction, 4.3).
	TasEdPhysReset				();
	if (TasEdWorldFrozen())
		TasEdWorldSetFrozen		(false);
	m_tick_valid				= false;
	m_live_due_ms				= 0.f;
	m_live_clock.Start			();
	m_live_wall.Start			();
	m_live_paced_from			= 0;
	m_state						= eStateLive;
	Changed						();
	return m_program;
}

// The frames of a live run follow its pace: real time runs as many ticks as the wall clock asks for,
// "as outside" runs the engine's own frames, "fast" fills the time slice. The precache's frames are
// Pass frames, as the engine runs them anyway.
ETASEdFramePlan CSession::PlanLive()
{
	if (m_req_pause)
	{
		m_req_pause				= false;
		if (!m_live_ended)
		{
			EndLive				("stopped by request");
			m_live_end_kind		= eLiveEndRequest;
		}
	}
	if (m_live_ended)
	{
		FinishLive				();
		return eTASEdHold;
	}
	if (Device.dwPrecacheFrame)
	{
		// Not paced and not counted in the wall time of the run.
		m_live_due_ms			= 0.f;
		m_live_clock.Start		();
		m_live_wall.Start		();
		m_live_paced_from		= (u32)m_live.Size();
		return eTASEdPass;
	}
	// A script's pause item pauses the device, and the device turns every plan that asks for ticks into a
	// held frame while it is paused or the window is inactive; a held frame never calls the replayer, so
	// the script could not unpause itself and the run would never go on (spec F3). The engine's own
	// passing frame runs the replayer's cells of paused frames. While the main menu is active the plan
	// stays a held frame (spec U2): the menu pauses the device too. Like a precache frame, a passing
	// frame of a paused game is not paced and not counted in the wall time of the run: the real-time
	// pace goes on from the first tick after the pause instead of making up every paused frame.
	if ((Device.Paused() || !Device.b_is_Active) && !(MainMenu() && MainMenu()->IsActive()))
	{
		m_live_due_ms			= 0.f;
		m_live_clock.Start		();
		m_live_wall.Start		();
		m_live_paced_from		= (u32)m_live.Size();
		return eTASEdPass;
	}
	if (m_live_pace == 1)
		return eTASEdPass;
	if (m_live_pace == 2)
		return eTASEdTicks;
	m_live_due_ms				+= m_live_clock.GetElapsed_sec() * 1000.f;
	m_live_clock.Start			();
	if (m_live_due_ms > c_play_due_max_ms)
		m_live_due_ms			= c_play_due_max_ms;
	return m_live_due_ms >= NextLiveTickMs() ? eTASEdTicks : eTASEdHold;
}

// A tutorial or cutscene sequence is running. Not has_active_tutotial(): its pointer outlives the sequence until a
// scheduler update, which a paused game does not run (game_cl_base.cpp).
static bool TutorialRunning() { return g_tutorial && g_tutorial->IsActive(); }

BOOL CSession::AfterLiveTick()
{
	if (m_live_ended)
		return FALSE;
	// A frame on which no tick ran under the script's pause: the live run ends there as the prediction does (design
	// 2026-11-25-tas-pulses-keep-prediction, 10). A running tutorial or cutscene (one that pauses the device for its
	// own length, or a hint on screen) is waited out: the prediction never plays one (Lua is gated in the frozen
	// world), the sequence ends on its own clock, and the count goes on after it. On such a frame the device ends a
	// Ticks batch anyway (no advance), and a Pass frame does not read the result.
	if (!TASLockstepAdvancedThisFrame())
	{
		if (ScriptPause() && !TutorialRunning())
			LivePausedFrame();
		if (m_live_ended)
			return FALSE;
	}
	else
		m_paused_frames		= 0;
	if (m_live_pace == 1)
		return FALSE;
	if (m_live_pace == 0)
	{
		// Real time runs every tick that is due; the safety slice keeps pause and stop answering when a
		// tick costs more than its length.
		m_live_due_ms			-= NextLiveTickMs();
		return m_live_due_ms >= NextLiveTickMs() && m_slice.GetElapsed_sec() * 1000.f < c_realtime_slice_ms ? TRUE : FALSE;
	}
	if (m_slice.GetElapsed_sec() * 1000.f >= c_live_slice_ms)
		return FALSE;
	return TRUE;
}

// The length of the next live tick: the predicted path's, else the last live tick's.
float CSession::NextLiveTickMs() const
{
	const size_t index			= m_live.Size();
	if (index && index < m_path.Size())
	{
		const u32 ms			= m_path.At(index).time_ms - m_path.At(index - 1).time_ms;
		if (ms)
			return (float)ms;
	}
	if (index >= 2)
	{
		const u32 ms			= m_live.At(index - 1).time_ms - m_live.At(index - 2).time_ms;
		if (ms)
			return (float)ms;
	}
	return 10.f;
}

// The end is decided here; it is applied by the next PlanFrame, on a frame boundary.
void CSession::EndLive(const std::string& reason)
{
	if (m_live_ended)
		return;
	m_live_ended				= true;
	m_live_end_reason			= reason;
}

// A level changer while a session exists (spec F14): nothing is sent and nothing is written. A
// live run ends there; the frozen world cannot reach a changer.
void CSession::OnLevelChangeRequested(LPCSTR changer_name)
{
	LPCSTR name					= changer_name && changer_name[0] ? changer_name : "?";
	Msg							("%s level change not sent: level changer '%s' (a session is open)", c_log_prefix, name);
	FlushLog					();
	TasEdWorldLogChangerContact	();
	if (m_state != eStateLive || m_live_ended)
	{
		// A Yes found by the game's exact contact test while the world is frozen: the frozen world's own test
		// raises nothing then, so the touch marks the changer's contact and the approved verdict here (exact).
		if (TasEdWorldFrozen())
			TasEdWorldNotice		(eNoticeLevelChanger | eNoticeLevelChangeApproved | eNoticeLevelChangeExact, name);
		AdvOnLevelChange			(name);		// a run whose world is live ends there too (TasEdAdvance.cpp)
		return;
	}
	string256					reason;
	m_live_changer_tick			= m_live.Size() ? (u32)m_live.Size() - 1 : 0;
	Msg							("%s level change approved at tick %u", c_log_prefix, m_live_changer_tick);
	_snprintf_s					(reason, sizeof(reason), _TRUNCATE, "level changer '%s' at tick %u", name, m_live_changer_tick);
	EndLive						(reason);
	m_live_end_kind				= eLiveEndChanger;
}

// A level changer was answered No while a session exists (spec 5.2): nothing is sent and the run never ends
// here; the box's effects and the reject warp are the level's (CLevel::tas_change_level_answer).
void CSession::OnLevelChangeRejected(LPCSTR changer_name, u16 changer_id)
{
	LPCSTR name					= changer_name && changer_name[0] ? changer_name : "?";
	const u32 tick				= (m_state == eStateLive && !m_live_ended) ? (m_live.Size() ? (u32)m_live.Size() - 1 : 0) : (m_cursor ? m_cursor - 1 : 0);
	Msg							("%s level change rejected: '%s' at tick %u", c_log_prefix, name, tick);
	FlushLog					();
	// The warp lands only at a changer that has a reject point; without one the actor stays inside.
	bool stays					= true;
	for (u32 i = 0; i < g_lchangers.size(); ++i)
		if (g_lchangers[i]->ID() == changer_id) {
			Fvector p, r;
			stays				= !g_lchangers[i]->get_reject_pos(p, r);
			break;
		}
	// The sample of this tick carries the verdict mark in the frozen world. A live sample carries no notices
	// (they come from the frozen world's hooks), so a live No is kept as its tick for the statistics tile and
	// shows in the log.
	if (TasEdWorldFrozen())
		TasEdWorldNotice		(eNoticeLevelChangeRejected | (stays ? eNoticeLevelChangeStays : 0), name);
	else if (m_state == eStateLive && !m_live_ended)
	{
		m_live_reject_tick		= tick;
		m_live_reject_stays		= stays;
	}
}

// A text that reaches the session during a live run ends that run at once through its regular end, and
// the text joins the reload of that end (the controller's ruling on C-M8 of the whole-branch review: the
// run verifies a text that is no longer the document's, and letting it run on costs the route's length
// for a verdict that cannot stand). The caller applies the text in the same pass, so its reset of the
// verdict and of the live run follows at once: no frame shows the ended run's verdict for the new text.
void CSession::EndLiveForText()
{
	if (m_state == eStateLive)
	{
		// The regular end: its line, the count, the judge, and the reload to the tick before the run,
		// which the text joins (the Booting branch of ApplyTimeRequests).
		if (!m_live_ended)
		{
			EndLive				(c_text_changed_live_reason);
			m_live_end_kind		= eLiveEndRequest;
		}
		FinishLive				();
		return;
	}
	// The live boot: the boot under way is that one reload. The run is counted and gets its line with no
	// sample; no second load starts, and the boot goes on as a reset's (TakeOver, not TakeOverLive).
	m_live_ended				= false;
	m_live_valid				= true;
	Msg							("%s live ended: %s ticks=0 wall_ms=0 paced_ticks=0", c_log_prefix, c_text_changed_live_reason);
	FlushLog					();
	++m_live_runs;
	CompareLive					();
	m_target					= m_live_return;
	m_rerun						= true;
	m_after_difference			= false;
	m_armed						= false;
	m_state						= eStateBooting;
	Changed						();
}

// The live run ended: the program stops, the comparison sets the verification, and the session
// returns to Edit through a reset and a re-run to the tick the playhead had. The predicted path is
// kept.
void CSession::FinishLive()
{
	StopProgram					();
	SStrafebotJumpSummary		summary;
	while (StrafebotTakeJumpSummary(summary))
		;
	m_live_ended				= false;
	m_live_valid				= true;
	// The wall time of the paced part: from the takeover, or the last precache frame, to the end.
	const u32 paced				= (u32)m_live.Size() > m_live_paced_from ? (u32)m_live.Size() - m_live_paced_from : 0;
	Msg							("%s live ended: %s ticks=%u wall_ms=%u paced_ticks=%u", c_log_prefix, m_live_end_reason.c_str(), (u32)m_live.Size(),
								(u32)(m_live_wall.GetElapsed_sec() * 1000.f), paced);
	FlushLog					();
	// Every live run that ended is counted, also one without a sample (the wait of a save's
	// verification ends with it).
	++m_live_runs;
	// A live run at whose end tas_grenade_stable is not the value the path was made with is no evidence for that path
	// (design 2026-12-09-tas-grenade-stable, S12 (b)): it is dropped, not judged (CompareLive finds no sample), and the
	// takeover of the return records the path anew (S12 (c)).
	if (EnvGrenadeStableDiffers())
	{
		Msg						("%s live run not judged: tas_grenade_stable is %d, the path was made with %d", c_log_prefix,
								 g_tas_grenade_stable ? 1 : 0, m_env_grenade_stable ? 1 : 0);
		FlushLog				();
		EnvDropLive				();
	}
	CompareLive					();
	StartReset					(m_live_return, false);
}

void CSession::CompareLive()
{
	// A live run that recorded no sample (a level change requested before the first one) compared
	// nothing: the verification stays as it was.
	if (!m_live.Size())
	{
		Changed					();
		return;
	}
	// Under a work range the prediction ends at the work-range end; the samples kept beyond it (FinishRun)
	// are there to be compared when the range grows, they are not predicted by this request. A verdict
	// judges the prediction, and the path it names (its hash, ticks and finish, which a save stores) must
	// be the path it judged: the kept samples go, the verdict covers the ticks up to the work-range end,
	// and a range that grows again simulates them anew and judges the kept live run once more (fix round
	// 3 of Task 12, point 5: before, the verdict covered the kept samples and named tick 722 for a
	// prediction to tick 150). A live run that proves nothing (stopped by request before the end) leaves
	// path and verdict as they are.
	const bool work_range		= m_status.horizon == eHorizonLimit && m_limit != u32(-1) && m_status.tick >= m_limit && m_path.Size() > m_status.tick + 1;
	CPath						judged;
	if (work_range)
	{
		judged					= m_path;
		judged.Truncate			(m_status.tick + 1);
	}
	SCompare					result;
	// Verify within blast spread (design 2026-12-08-tas-grenade-prediction, N18): from the first sample of the judged path with
	// a blast hit on the actor (kNoticeBlastHit) on, position and velocity are compared within the three limits. A path
	// without one, and the position limit 0, compare exactly as before.
	SBlastTolerance				tol;
	tol.from					= FirstBlastHit(work_range ? judged : m_path);
	tol.pos						= g_tas_editor_verify_blast_pos;
	tol.vel						= g_tas_editor_verify_blast_vel;
	tol.ticks					= g_tas_editor_verify_blast_ticks > 0 ? (unsigned)g_tas_editor_verify_blast_ticks : 0u;
	// The limits of this verdict, for the dump (a later console change does not rewrite them).
	m_status.verify_blast_lim_pos	= tol.pos;
	m_status.verify_blast_lim_vel	= tol.vel;
	m_status.verify_blast_lim_ticks	= (int)tol.ticks;
	SBlastSeen					seen;
	seen.used					= false;
	seen.pos					= 0.f;
	seen.vel					= 0.f;
	seen.tick					= -1;
	seen.diff_pos				= -1.f;
	seen.diff_vel				= -1.f;
	const ELiveVerdict path_r	= JudgeLiveRun(work_range ? judged : m_path, m_status.horizon, m_live, (ELiveEnd)m_live_end_kind, result, &tol, &seen);
	if (tol.from >= 0)
	{
		Msg						("%s live judge blast spread: from=%d limits=%.2f/%.2f/%u used=%d pos=%.4f vel=%.4f tick=%d differs=%d:%s diff_pos=%.4f diff_vel=%.4f",
								 c_log_prefix, tol.from, tol.pos, tol.vel, tol.ticks, seen.used ? 1 : 0, seen.pos, seen.vel, seen.tick, result.tick,
								 result.field.empty() ? "-" : result.field.c_str(), seen.diff_pos, seen.diff_vel);
		FlushLog				();
	}
	// E1 (plan 2026-12-03-tas-loot-live-vs-true): the fields that are not in the trace record (weight, items, belt,
	// inventory, bag, health, power) up to the prediction's first unvouching notice; a health or power difference after a
	// recorded hit on the actor by another object is a warning. The hit record (engine, TASReplayer.h) still holds the
	// live run's hits: it is cleared at the next program start.
	std::vector<SJudgeHit>		hits;
	const u32 hit_count			= TASHitRecordCount();
	for (u32 k = 0; k < hit_count; ++k)
	{
		STASHitRecord			rec;
		if (!TASHitRecordGet(k, rec))
			break;
		SJudgeHit				hit;
		hit.tick				= rec.st;
		hit.who					= rec.who[0] ? rec.who : "-";
		hits.push_back			(hit);
	}
	// The prediction's own strikes on the actor (design 2026-12-06-tas-electra-prediction, A8): a strike the prediction has
	// and the live run lacks (one at the cut-off) leaves a health difference with no live hit; it is explained by the
	// predicted strike, as a live hit explains one.
	const size_t judged_size	= work_range ? judged.Size() : m_path.Size();
	for (size_t i = 0; i < judged_size; ++i)
	{
		if (!(m_path.At(i).notices & kNoticeZoneStrike) || !ZoneStrikeHitsActor(MovedObjectName((u32)i)))
			continue;
		SJudgeHit				hit;
		hit.tick				= (int)i;
		const char* name		= MovedObjectName((u32)i);
		hit.who					= std::string("prediction:") + (name && *name ? name : "zone");
		hits.push_back			(hit);
	}
	// The prediction's blast hits on the actor (design 2026-12-08-tas-grenade-prediction, N13): every bit 31 sample is a hit
	// "prediction:<section> blast" (the section, the text before the first '|' of its notice object), as a zone strike is;
	// the bit itself decides, never the name. The last one at or before the first difference names the reason below.
	for (size_t i = 0; i < judged_size; ++i)
	{
		if (!(m_path.At(i).notices & kNoticeBlastHit))
			continue;
		SJudgeHit				hit;
		hit.tick				= (int)i;
		const std::string section	= BlastObjectSection(MovedObjectName((u32)i));
		hit.who					= section.empty() ? std::string("prediction:grenade blast") : "prediction:" + section + " blast";
		hits.push_back			(hit);
	}
	SExtraJudge					extra;
	const ELiveVerdict r		= JudgeLiveExtras(work_range ? judged : m_path, m_live, path_r, result, hits, extra);
	Msg							("%s live judge extras: compared=%d cut=%d first=%d:%s verdict=%s tick=%d field=%s warning=%d:%s hit=%s@%d hits=%u",
								 c_log_prefix, extra.compared, extra.cut_tick, extra.raw_tick, extra.raw_field.empty() ? "-" : extra.raw_field.c_str(),
								 extra.tick >= 0 ? "differs" : extra.warn_tick >= 0 ? "warning" : "equal", extra.tick, extra.field.empty() ? "-" : extra.field.c_str(),
								 extra.warn_tick, extra.warn_field.empty() ? "-" : extra.warn_field.c_str(), extra.hit_who.empty() ? "-" : extra.hit_who.c_str(),
								 extra.hit_tick, hit_count);
	FlushLog					();
	FindAlsoAutostarts			();
	if (work_range && r != eVerdictUnchanged)
	{
		Msg						("%s verification of the work range: the samples kept beyond tick %u are dropped", c_log_prefix, m_status.tick);
		FlushLog				();
		TruncateFrom			(m_status.tick + 1);
		if (m_playhead >= m_path.Size())
			m_playhead			= (u32)m_path.Size() - 1;
	}
	if (r == eVerdictUnchanged)
	{
		// A run stopped by request agreed as far as it went: it proves nothing, the verification stays.
		// So does a comparison of no tick (the live run executed an item on tick 0 that the frozen
		// world stopped before).
		if (result.at_break)
		{
			// The live run stopped before an item the prediction goes on past (quicksave, quickload, escape): it vouches
			// for the ticks it covered only.
			char				agrees[48];
			if (result.tick < 0)
				_snprintf_s		(agrees, sizeof(agrees), _TRUNCATE, "nothing compared");
			else
				_snprintf_s		(agrees, sizeof(agrees), _TRUNCATE, "agrees to tick %d", result.tick);
			_snprintf_s			(m_status.verify_reason, sizeof(m_status.verify_reason), _TRUNCATE, "live run %s at tick %u: %s",
								 m_live_end_reason.c_str(), (u32)m_live.Size() - 1, agrees);
		}
		else if (result.tick < 0)
			sprintf_s			(m_status.verify_reason, sizeof(m_status.verify_reason), "nothing compared: the item at tick 0 runs in the live run only");
		else
			sprintf_s			(m_status.verify_reason, sizeof(m_status.verify_reason), "live run stopped at tick %d", result.tick);
		Changed					();
		return;
	}
	m_status.verify_tick		= u32(-1);
	m_status.verify_reason[0]	= 0;
	// The living world is not the same world at another pace (play test P2): a verdict says at which
	// pace its live run ran. Real time and the engine's own frames are the game's pace.
	m_status.verify_fast		= m_live_pace == 2 ? TRUE : FALSE;
	// N18: set below for a VERIFIED kind that held only within blast spread.
	m_status.verify_blast		= FALSE;
	m_status.verify_blast_pos	= 0.f;
	m_status.verify_blast_vel	= 0.f;
	m_status.verify_blast_tick	= -1;
	std::string					reason;
	if (r == eVerdictDiffers)
	{
		m_status.verify			= eVerifyDiffers;
		m_status.verify_tick	= (u32)result.tick;
		// The notices the predicted path has within the ticks before the difference.
		u32 notices				= 0;
		const int from			= result.tick > c_notice_window ? result.tick - c_notice_window : 0;
		for (int i = from; i <= result.tick && i < (int)m_path.Size(); ++i)
			notices				|= m_path.At(i).notices;
		reason					= "field " + result.field;
		// N18: a difference beyond the blast spread names the distance and the limit it exceeds.
		if (result.field == kFieldBlastPos || result.field == kFieldBlastVel)
		{
			const bool pos		= result.field == kFieldBlastPos;
			char				spread[96];
			_snprintf_s			(spread, sizeof(spread), _TRUNCATE, pos ? " %.4f m, limit %.2f m within +-%u ticks" : " %.4f m/s, limit %.2f m/s within +-%u ticks",
								 pos ? seen.diff_pos : seen.diff_vel, pos ? tol.pos : tol.vel, tol.ticks);
			reason				+= spread;
		}
		reason					+= "; notices:";
		if (!notices)
			reason				+= " none";
		bool first				= true;
		for (u32 bit = 0; bit < kNoticeBits; ++bit)
		{
			if (!(notices & (1u << bit)))
				continue;
			reason				+= first ? " " : ", ";
			reason				+= NoticeName(bit);
			first				= false;
		}
		// N13: a difference after a blast hit (the launch is approximate; two live runs differ there too).
		int blast_hit_at		= -1;
		for (int i = 0; i <= result.tick && i < (int)m_path.Size(); ++i)
			if (m_path.At(i).notices & kNoticeBlastHit)
				blast_hit_at	= i;
		if (blast_hit_at >= 0)
		{
			char				words[96];
			_snprintf_s			(words, sizeof(words), _TRUNCATE, "; after the grenade blast at tick %d: a blast's launch is approximate", blast_hit_at);
			reason				+= words;
		}
	}
	else
	{
		// Outside the editor without lockstep the game replays the script in legacy frames: the verification
		// holds for the lockstep replay only (SOpenInfo::lockstep_outside).
		m_status.verify			= !m_info.lockstep_outside ? eVerifyVerifiedLockstepOnly : m_also_autostarts.empty() ? eVerifyVerified : eVerifyVerifiedAlone;
		// N18: verified only because the blast tolerance passed some sample after the first blast hit. The reason starts
		// with the spread; the judge's own words follow after "; ".
		std::string				blast_words;
		if (seen.used)
		{
			m_status.verify_blast		= TRUE;
			m_status.verify_blast_pos	= seen.pos;
			m_status.verify_blast_vel	= seen.vel;
			m_status.verify_blast_tick	= seen.tick;
			char				words[160];
			_snprintf_s			(words, sizeof(words), _TRUNCATE, "within blast spread from tick %d: pos <= %.3f m (limit %.2f), vel <= %.3f m/s (limit %.2f), +-%u ticks",
								 tol.from, seen.pos, tol.pos, seen.vel, tol.vel, tol.ticks);
			blast_words			= words;
		}
		if (m_live_end_kind == eLiveEndChanger && r == eVerdictVerified)
		{
			// Reaching the changer is the end of a level script's run.
			m_status.verify_tick	= result.tick >= 0 ? (u32)result.tick : u32(-1);
			reason				= m_live_end_reason;
		}
		else if (r == eVerdictVerifiedToHorizon)
		{
			m_status.verify_tick	= (u32)result.horizon_tick;
			string256			text;
			if (result.at_break)
				_snprintf_s		(text, sizeof(text), _TRUNCATE, "compared to tick %d: the live run %s at tick %u", result.horizon_tick, m_live_end_reason.c_str(), (u32)m_live.Size() - 1);
			else if (result.horizon_tick + 1 < (int)m_path.Size())
				sprintf_s		(text, sizeof(text), "compared to tick %d: the item at tick %d runs in the live run only", result.horizon_tick, result.horizon_tick + 1);
			else
				sprintf_s		(text, sizeof(text), "prediction ends at tick %d", result.horizon_tick);
			reason				= text;
		}
		if (!blast_words.empty())
			reason				= reason.empty() ? blast_words : blast_words + "; " + reason;
	}
	// A health or power difference explained by a hit on the actor (E1): the verdict stands, the reason says so.
	if (r != eVerdictDiffers && extra.warn_tick >= 0)
	{
		char					warning[160];
		_snprintf_s				(warning, sizeof(warning), _TRUNCATE, "%s%s differs from tick %d: hit by %s at tick %d", reason.empty() ? "" : "; ",
								 extra.warn_field.c_str(), extra.warn_tick, extra.hit_who.c_str(), extra.hit_tick);
		reason					+= warning;
	}
	strncpy_s					(m_status.verify_reason, sizeof(m_status.verify_reason), reason.c_str(), _TRUNCATE);
	Changed						();
}

// The scripts that would start with this one outside the editor (spec 7.7, R10), by the rule of
// ProjectAlsoAutostarts: from the path's first sample, before the path has one from the actor of the save.
void CSession::FindAlsoAutostarts()
{
	float position[3]			= { m_open_start[0], m_open_start[1], m_open_start[2] };
	if (m_path.Size())
	{
		const SSample& start	= m_path.At(0);
		position[0] = start.pos[0]; position[1] = start.pos[1]; position[2] = start.pos[2];
	}
	ProjectAlsoAutostarts		(m_info.script_key, m_info.script_type, tasg::NormalizeLevelKey(m_info.level_name).c_str(), position, m_also_autostarts);
}

}
