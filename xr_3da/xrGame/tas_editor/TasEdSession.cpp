#include "stdafx.h"
#include "../Actor.h"
#include "../TasFrozenWindows.h"
#include "../ActorCondition.h"
#include "../CharacterPhysicsSupport.h"
#include "../PHMovementControl.h"
#include "../MainMenu.h"
#include "../inventory.h"
#include "../Grenade.h"
#include "../InventoryOwner.h"
#include "../TasEventLog.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the rest of the file: templates of those headers are instantiated at its end,
// and the game headers above re-enable it, so they come first.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdJobs.h"
#include "TasEdWorld.h"
#include "TasEdPhysics.h"
#include "TasEdInput.h"
#include "TasEdView.h"
#include "TasEdLiveBlast.h"
#include "core/TasEdHorizon.h"
#include "../../TASLockstep.h"
#include "../../Strafebot.h"
#include "../../TASReplayer.h"
#include "../../TASLevelChange.h"

// The state of a session, what it records per tick, and the horizon (spec 7.2, 7.6). The opening,
// the boots and the end of a session are in TasEdSessionBoot.cpp.

extern int g_tas_editor_stall_seconds;      // TasEdConsole.cpp
extern BOOL g_tas_grenade_stable;           // console_commands.cpp: tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S1)
void TasMainMenuMirror(bool open);          // UIGameSP.cpp
bool TasMainMenuMirrorOpen();               // UIGameSP.cpp
void TasLootMirror(bool open, u16 owner_id); // UIGameSP.cpp
void TasLootMirrorClose(const char* by);    // UIGameSP.cpp
bool TasLootMirrorOpen();                   // UIGameSP.cpp
u16  TasLootMirrorOwner();                  // UIGameSP.cpp

namespace tased {

namespace {
	const char* const	c_log_prefix			= "[tas_editor]";
	const u32			c_tail_ms				= 2000;		// script time after the program's end
	const u32			c_rest_ticks			= 50;		// samples without movement that make a pending wait a stall
	const u32			c_past_prediction_ticks	= 200;		// a live run ends this many ticks after the prediction's last tick
	const u32			c_limit_ms				= 30 * 60 * 1000;
	// Notices after which the prediction is not trusted any more (spec W3, W6, W9).
	const u32			c_unvouching_notices	= eNoticeShellContact | eNoticeCharacterContact | eNoticeBreakable | eNoticeAnomaly
											| eNoticeLevelChanger | eNoticeScriptZone | eNoticeCapture | eNoticeBeyondOnline
												| eNoticeForeignEvent | eNoticeItemNotRun | eNoticeReload | eNoticeLauncher | eNoticeGrenade
												| eNoticeNotPredicted | eNoticeUiDoubleClickRealTime;
	// The front end names the same set (core/TasEdPath.h) for the marks it draws and the reasons it gives.
	// eNoticeObjectMoved (bit 23) is not in it: a joined object is simulated as live, so its move is a point notice
	// that makes a mark (kNoticesPoint; design 2026-11-27-tas-physics-prediction, 6.3). eNoticeSettlingContact (bit 24) is not
	// in it either: a point notice and a mark (design 2026-12-01-tas-corpse-ragdoll-prediction, 6).
	typedef char		c_unvouching_notices_check[c_unvouching_notices == kNoticesUnvouching ? 1 : -1];
	// The notice of a click in the loot window mirror on a corpse that still holds items (design
	// 2026-12-01-tas-corpse-use-prediction, 6): the items the click takes live are not moved in the frozen world. A point
	// notice for now; eNoticeItemNotRun would make it unvouching (the wording reads right for both, NoticeReason).
	const u32			c_loot_click_notice		= eNoticeItemNoEffect;

	u32 float_bits(float f)
	{
		u32 bits;
		CopyMemory(&bits, &f, sizeof(bits));
		return bits;
	}

	// The first field in which a re-run sample differs from the recorded one, or NULL. The flags are
	// not compared: they are set afterwards from the strafebot's jump summaries.
	LPCSTR SampleDifference(const SSample& a, const SSample& b)
	{
		static const char* const names[3][3] = { { "pos.x", "pos.y", "pos.z" }, { "vel.x", "vel.y", "vel.z" }, { "body.x", "body.y", "body.z" } };
		if (a.tick != b.tick)								return "tick";
		if (a.steps != b.steps)								return "steps";
		if (a.time_ms != b.time_ms)							return "time_ms";
		for (int k = 0; k < 3; ++k)
		{
			if (float_bits(a.pos[k]) != float_bits(b.pos[k]))	return names[0][k];
			if (float_bits(a.vel[k]) != float_bits(b.vel[k]))	return names[1][k];
			if (float_bits(a.body[k]) != float_bits(b.body[k]))	return names[2][k];
		}
		if (float_bits(a.yaw) != float_bits(b.yaw))			return "yaw";
		if (float_bits(a.pitch) != float_bits(b.pitch))		return "pitch";
		if (a.mstate != b.mstate)							return "mstate";
		if (a.mstate_wishful != b.mstate_wishful)			return "mstate_wishful";
		if (a.airborne != b.airborne)						return "airborne";
		if (float_bits(a.health) != float_bits(b.health))	return "health";
		if (float_bits(a.power) != float_bits(b.power))		return "power";
		if (a.contact != b.contact)							return "contact";
		if (a.notices != b.notices)							return "notices";
		if (a.cell_begin != b.cell_begin)					return "cell_begin";
		if (a.cell_end != b.cell_end)						return "cell_end";
		if (a.wait_kind != b.wait_kind)						return "wait_kind";
		if (a.item != b.item)								return "item";
		return 0;
	}

	bool same_motion(const SSample& a, const SSample& b)
	{
		for (int k = 0; k < 3; ++k)
			if (float_bits(a.pos[k]) != float_bits(b.pos[k]) || float_bits(a.vel[k]) != float_bits(b.vel[k]))
				return false;
		return true;
	}

	// A sample of a live world (an advance's live part, the live prediction) whose tick holds the live hit record of the
	// actor's own grenade blast carries kNoticeBlastHit, as the frozen world's landing does (design 2026-12-08-tas-grenade-
	// prediction, N18, review round 3): the judge then takes it as a predicted hit and the Verify tolerance starts there. It
	// has no notice object, so it reads the neutral fallback sentence. The record's st is the replayer's script tick, which in
	// the frame's early phases (CActor::Hit in ProcessGameEvents) is the path tick before: the hit of st lands on sample st + 1,
	// the tick the frozen world marks. A frozen sample is left as it is. With tas_editor_predict_grenades 0 no sample is
	// marked, so the notices stay those of the editor before grenade prediction (N1). With tas_grenade_stable 1 no sample is
	// marked either (design 2026-12-09-tas-grenade-stable, S10): a stable blast is exact, so no live sample gets bit 31.
	SSample live_blast_hit_mark(const SSample& sample, u32 index)
	{
		if (!g_tas_editor_predict_grenades || g_tas_grenade_stable || TasEdWorldFrozen() || !index || (sample.notices & kNoticeBlastHit))
			return sample;
		u32 count			= TASHitRecordCount();
		if (count > 1024)
			count			= 1024;
		// The records are in tick order: from the last one back to those before this sample's tick.
		for (u32 k = count; k-- > 0;)
		{
			STASHitRecord	rec;
			if (!TASHitRecordGet(k, rec))
				continue;
			if (rec.st + 1 < (int)index)
				break;
			if (rec.st + 1 == (int)index && !strcmp(rec.who, "actor(grenade blast)"))
			{
				SSample		marked	= sample;
				marked.notices		|= kNoticeBlastHit;
				return marked;
			}
		}
		return sample;
	}

	CSession s_session;
	u32 s_open_serial = 0;     // sessions opened in this process (TasEdSessionSerial)
}

CSession& Session()
{
	return s_session;
}

bool SessionActive()
{
	return s_session.State() != eStateIdle;
}

CSession::CSession() :
	m_state(eStateIdle), m_req_open(false), m_req_close(false), m_req_close_stay(false), m_req_close_to(0), m_borrowed_valid(false),
	m_boot_title_seen(false), m_boot_stay(false), m_boot_level_change(false), m_hr_needed(false), m_hr_phase(false), m_hr_reloaded(false), m_sr_needed(false), m_sr_phase(false), m_sr_armed(false), m_sr_reloaded(false), m_credit_entry(false), m_program(0), m_break_cell(u32(-1)),
	m_tick_valid(false), m_program_running(false), m_own_stop(false), m_foreign_stop(false), m_foreign_stop_aid(u32(-1)), m_finish_index(-1), m_wait_since(0), m_wait_ip(0), m_wait_kind(0),
	m_rest_ticks(0), m_notices_all(0), m_first_notice(-1), m_end_index(u32(-1)), m_end_notices(0), m_end_item(false), m_end_item_was(0), m_playhead(0), m_revision(0), m_path_revision(0), m_live_runs(0), m_live_refusals(0),
	m_req_reset(false), m_req_seek(false), m_req_play(false), m_req_pause(false), m_req_text(false), m_req_limit(false),
	m_req_seek_tick(0), m_req_play_speed(1.f), m_req_limit_tick(u32(-1)), m_cursor(0), m_target(u32(-1)), m_rerun(false),
	m_text_changed(false), m_compare(false), m_rerun_differs(u32(-1)), m_return_to(u32(-1)), m_text_return(u32(-1)), m_extend(false), m_limit_moved(false), m_limit(u32(-1)), m_known_horizon(0),
	m_sim_render(false), m_play_speed(1.f), m_play_due_ms(0.f), m_req_live(false), m_req_live_pace(0), m_live_pace(0),
	m_live_valid(false), m_live_finish(-1), m_live_ended(false), m_live_return(0), m_live_due_ms(0.f), m_perturb_tick(u32(-1)),
	m_after_difference(false), m_armed(false), m_hold_rest(false), m_text_refused(false), m_perturb_every(false), m_perturb_count(0),
	m_live_end_kind(eLiveEndScript), m_live_reject_tick(u32(-1)), m_live_reject_stays(false), m_live_changer_tick(u32(-1)), m_rejudge_due(false), m_live_paced_from(0), m_play_from(0),
	m_req_selftest(false), m_selftest(0), m_lift_tick(u32(-1)), m_lift_metres(0.f), m_ck(0),
	m_item_notices(0), m_item_opcode(0), m_paused_frames(0), m_thr(0), m_stop_index(u32(-1)),
	m_run_serial(0), m_env_grenade_stable(g_tas_grenade_stable ? TRUE : FALSE), m_env_refused(-1)
{
	ZeroMemory(&m_run_origin, sizeof(m_run_origin));
	ZeroMemory(&m_path_origin, sizeof(m_path_origin));
	ZeroMemory(&m_info, sizeof(m_info));
	m_hr_name[0]	= 0;
	m_sr_name[0]	= 0;
	m_boot_save[0]	= 0;
	ZeroMemory(&m_trace_header, sizeof(m_trace_header));
	ZeroMemory(&m_tick, sizeof(m_tick));
	ZeroMemory(&m_status, sizeof(m_status));
	m_start_capture.valid = false;
	ZeroMemory(&m_start_capture.actor, sizeof(m_start_capture.actor));
	m_status.unvouched_from	= u32(-1);
	m_status.verify_tick	= u32(-1);
}

bool CSession::RequestsPending() const
{
	return OwnRequestsPending() || (m_state != eStateIdle && ModelPending());
}

bool CSession::OwnRequestsPending() const
{
	return m_req_open || m_req_close || m_req_reset || m_req_seek || m_req_play || m_req_pause || m_req_text || m_req_limit || (m_limit_moved && m_state == eStateEdit) || m_req_live || m_req_selftest || m_selftest || CkPending();
}
ESessionState CSession::State() const				{ return m_state; }
const SOpenInfo& CSession::Info() const				{ return m_info; }
const std::string& CSession::Text() const			{ return m_text; }
const std::string& CSession::NextText() const		{ return m_req_text ? m_req_text_bytes : m_text; }
const CPath& CSession::Path() const					{ return m_path; }
const CPath* CSession::LivePath() const				{ return m_live_valid ? &m_live : NULL; }
const std::string& CSession::AlsoAutostarts() const	{ return m_also_autostarts; }
u32 CSession::Playhead() const						{ return m_playhead; }
u32 CSession::SimulatedTo() const
{
	if (m_text_changed)
		return 0;
	const u32 known			= CkKnownTo();
	return known < (u32)m_path.Size() ? known : (u32)m_path.Size();
}
u32 CSession::RerunDiffers() const					{ return m_rerun_differs; }
u32 CSession::Limit() const							{ return m_limit; }
void CSession::SetSimRender(bool render)			{ m_sim_render = render; }
u32 CSession::Revision() const						{ return m_revision; }
TASProgramId CSession::Program() const				{ return m_program; }
u32 CSession::NodeCount() const						{ return (u32)m_node_token.size(); }
int CSession::NodeToken(u32 node) const				{ return m_node_token[node]; }
const std::string& CSession::NodeText(u32 node) const	{ return m_node_text[node]; }
u32 CSession::NoticesAll() const					{ return m_notices_all; }
int CSession::FirstNoticeTick() const				{ return m_first_notice; }
void CSession::Changed()							{ ++m_revision; }
u32 CSession::PathRevision() const					{ return m_path_revision; }
const CPath& CSession::LiveRunPath() const			{ return m_live; }
// The live contact with a level changer of spec X14 (fix round 1 of Task 20 of plan 2): the live samples carry
// no changer notice (their notices come from the frozen world's hooks), so the tick on which the game's changer
// ended the run stands for it, while the samples it names are there.
u32 CSession::LiveRejectTick() const				{ return m_live_reject_tick < m_live.Size() ? m_live_reject_tick : u32(-1); }
bool CSession::LiveRejectStays() const				{ return m_live_reject_stays; }
u32 CSession::LiveChangerTick() const				{ return m_live_changer_tick < m_live.Size() ? m_live_changer_tick : u32(-1); }
float CSession::PlaySpeed() const					{ return m_play_speed; }
int CSession::FinishTick() const					{ return m_finish_index; }
const std::vector<SBotJump>& CSession::BotJumps() const	{ return m_bot_jumps; }
u32 CSession::LiveRuns() const						{ return m_live_runs; }
u32 CSession::LiveRefusals() const					{ return m_live_refusals; }
const std::string& CSession::BorrowedStrafebot(int index) const	{ return m_borrowed.strafebot[index]; }

// The strafebot state the user's game has outside the script, as the session found it (the values the
// replayer records at a program's start, spec A7): -1 when it cannot be read.
int CSession::AmbientStrafebot() const
{
	const std::string& on	= m_borrowed.strafebot[0];
	const std::string& side	= m_borrowed.strafebot[1];
	int value				= -1;
	if (on == "on" || on == "1" || on == "true")			value = 1;
	else if (on == "off" || on == "0" || on == "false")	value = 0;
	if (value < 0 || side.size() != 1 || side[0] < '0' || side[0] > '2')
		return -1;
	return value + 2 * (side[0] - '0');
}

void CSession::ReplaceTextSameProgram(const std::string& file_bytes)
{
	if (m_req_text)
		m_req_text_bytes	= file_bytes;
	else
		m_text				= file_bytes;
	Changed					();
}

void CSession::SetScriptPath(LPCSTR path)
{
	strncpy_s				(m_info.script_path, sizeof(m_info.script_path), path ? path : "", _TRUNCATE);
	Changed					();
}

void CSession::MarkStale(LPCSTR reason)
{
	m_status.status			= eStatusStale;
	strncpy_s				(m_status.reason, sizeof(m_status.reason), reason ? reason : "", _TRUNCATE);
	Changed					();
}

void CSession::SetVerifyStored(bool fast)
{
	// A verification stored under the same environment, which says whether the game outside replays in
	// lockstep (CSessionModel::Environment): without it the stored one holds for the lockstep replay only.
	m_status.verify			= m_info.lockstep_outside ? eVerifyVerifiedStored : eVerifyVerifiedStoredLockstepOnly;
	m_status.verify_fast	= fast ? TRUE : FALSE;
	// A verdict within blast spread is never stored (N18): a stored verification is a bit-equal one.
	m_status.verify_blast	= FALSE;
	m_status.verify_tick	= u32(-1);
	m_status.verify_reason[0]	= 0;
	Changed					();
}

void CSession::SetVerifyNote(LPCSTR note)
{
	if (m_status.verify != eVerifyNever)
		return;
	strncpy_s				(m_status.verify_reason, sizeof(m_status.verify_reason), note ? note : "", _TRUNCATE);
	Changed					();
}

const CSession::SStartCapture& CSession::StartCapture() const	{ return m_start_capture; }
const std::vector<std::string>& CSession::StartUsedNames() const	{ return m_start_used; }

void CSession::SetKnownHorizon(u32 tick)
{
	m_known_horizon			= tick;
}

// The progress of a run: its tick against the last known horizon (the run before, or the stored path
// at the open), at most 99 % until it stands (play test P15: it read 0 % to the end of every run).
void CSession::GetStatus(SStatus& out) const
{
	out = m_status;
	if (m_state == eStateFirstRun || m_state == eStateSimulating)
		out.simulated_percent = !m_known_horizon ? 0 : (m_cursor >= m_known_horizon ? 99 : m_cursor * 100 / m_known_horizon);
	else
		out.simulated_percent = m_path.Size() ? 100 : 0;
}

int CSession::TokenTick(int token_ordinal) const
{
	if (token_ordinal < 0 || token_ordinal >= (int)m_token_tick.size())
		return -1;
	if (token_ordinal < (int)m_token_wait_cell.size() && m_token_wait_cell[token_ordinal] >= 0)
		return token_ordinal < (int)m_token_resolve.size() ? m_token_resolve[token_ordinal] : -1;
	return m_token_tick[token_ordinal];
}

int CSession::TokenBeginTick(int token_ordinal) const
{
	if (token_ordinal < 0 || token_ordinal >= (int)m_token_tick.size())
		return -1;
	return m_token_tick[token_ordinal];
}

// The token ticks of one dispatch, at sample index. A token's first cell that ran sets its begin tick;
// a wait resolves on the first tick on which execution passed its last cell, that is ran the cell after
// it (a wait that is the program's last cell resolves when the program finishes, OnProgramStopped).
void CSession::RecordTickTokens(const STASEdTick& tick, int index)
{
	for (u32 cell = tick.cell_begin; cell < tick.cell_end && cell < m_cell_token.size(); ++cell)
	{
		const int token	= m_cell_token[cell];
		if (token >= 0 && token < (int)m_token_tick.size() && m_token_tick[token] < 0)
			m_token_tick[token] = index;
	}
	for (size_t token = 0; token < m_token_wait_cell.size() && token < m_token_resolve.size(); ++token)
	{
		const int wait	= m_token_wait_cell[token];
		if (wait < 0 || m_token_resolve[token] >= 0 || m_token_tick[token] < 0)
			continue;
		const u32 next	= u32(wait) + 1;
		// Passed: the cell after it ran, or execution stopped before it at the break cell.
		if ((tick.cell_begin <= next && next < tick.cell_end) || (tick.wait_kind == 7 && tick.ip == next))
			m_token_resolve[token] = index;
	}
}

// ---------------------------------------------------------------------------------------------
// The frame loop.

// With tas_editor_predict_loot the frozen world has its own game cursor (TasFrozenWindows.cpp): it is swapped into
// CUICursor for a frame that runs frozen ticks (or the Pass frame that runs cells), and out again at the next PlanFrame and
// before the render, which draw the editor's pointer. The live world has its own game cursor too (plan
// 2026-12-03-tas-loot-live-vs-true, D1), swapped in for every frame of a live world, hold frames included (their dialog
// Update reads it), so that the real mouse moves only the editor's pointer.
ETASEdFramePlan CSession::PlanFrame()
{
	TasFrozenCursorSwapOut			();
	const ETASEdFramePlan plan		= PlanFrameBody();
	if (g_tas_world_frozen)
	{
		if (plan != eTASEdHold)
			TasFrozenCursorSwapIn	();
	}
	else
		TasLiveCursorSwapIn			();
	return plan;
}

ETASEdFramePlan CSession::PlanFrameBody()
{
	m_slice.Start();
	SimRandomSeed();
	// The rest of the takeover frame of a return to tick 0 was held (TakeOver); it has ended.
	if (m_hold_rest)
	{
		m_hold_rest			= false;
		g_tas_editor_hold	= FALSE;
	}
	// An open and a close applied in the same frame: the open is dropped before anything is borrowed or
	// loaded, and nothing is sent.
	if (m_req_open && m_req_close)
	{
		Msg					("%s session closed before its boot", c_log_prefix);
		FlushLog			();
		Shutdown			();
		return eTASEdPass;
	}
	if (m_state != eStateIdle)
		ModelOnFrame		();
	SoftReloadWait		();     // an armed soft reload boot never waits for its live save point without end (TasEdSessionBoot.cpp)
	if (m_req_open)
	{
		m_req_open			= false;
		++s_open_serial;
		Borrow				();
		StartBoot			(false);
	}
	if (m_req_close)
	{
		m_req_close			= false;
		ApplyClose			();
		if (m_state == eStateIdle)
			return eTASEdHold;
	}
	AdvPlan				();     // the freeze of an advance, an advance that waits (TasEdAdvance.cpp)
	ApplyTimeRequests	();
	SelftestPlan		();
	CkPlan				();
	if (m_state != eStateIdle)
	{
		ViewFrame		(TicksOffRealTime());     // the view's camera of the frame and the mute of off-real-time ticks (TasEdView.h)
		// The editor's frame (TasEdFrame.cpp): input, shell with the model, view, renderers. While a boot
		// loads the level its input is dropped and nothing is drawn.
		FrameRun		(m_state == eStateBooting || m_state == eStateLiveBoot || m_state == eStateClosing);
	}
	// A frozen mode owns the frame: nothing of the loading picture is drawn over the scene and the
	// panels, also while a precache counts (x_ray.cpp). A boot is quiet by g_tas_editor_quiet_load; a
	// live run keeps the game's look.
	g_tas_editor_owns_frame	= (m_state == eStateFirstRun || m_state == eStateEdit || m_state == eStateSimulating
		|| m_state == eStatePlaying) ? TRUE : FALSE;
	switch (m_state)
	{
	case eStateBooting:
	case eStateLiveBoot:
	case eStateClosing:
		// Hold until the boot's first loading title, then frames exactly as outside the editor.
		return m_boot_title_seen ? eTASEdPass : eTASEdHold;
	case eStateFirstRun:
	case eStateSimulating:
		// The script's pause: the device turns a Ticks frame into a Hold frame while paused, and a Hold frame never
		// calls the replayer, so the script could not unpause itself. A Pass frame runs the replayer's cells of the
		// paused frame (design 2026-11-25-tas-pulses-keep-prediction, 4; the same as PlanLive).
		return ScriptPause() ? eTASEdPass : eTASEdTicks;
	case eStatePlaying:
		if (ScriptPause())
		{
			// Like PlanLive: the pace goes on from the first tick after the pause, not by making up every paused frame.
			m_play_due_ms	= 0.f;
			m_play_clock.Start();
			return eTASEdPass;
		}
		return PlayTickDue() ? eTASEdTicks : eTASEdHold;
	case eStateLive:
		return PlanLive();
	case eStateIdle:
		return eTASEdPass;
	default:
		return eTASEdHold;
	}
}

BOOL CSession::AfterTick()
{
	if (m_hold_rest)
	{
		// The takeover frame of a return to tick 0 ends here (TakeOver): no tick of it ran. (In an early start
		// the precache's camera sweep of this frame turned the device's camera; a first-person view draws the
		// actor's camera while the precache counts, ViewRenderCamera.)
		m_hold_rest			= false;
		g_tas_editor_hold	= FALSE;
		return FALSE;
	}
	if (m_state == eStateLive)
		return AfterLiveTick();
	if (m_state != eStateFirstRun && m_state != eStateSimulating && m_state != eStatePlaying)
		return FALSE;
	// A frame on which no tick ran (a paused frame of the script's pause, design 4) does none of the per-tick work.
	if (!TASLockstepAdvancedThisFrame())
	{
		if (ScriptPause())
			PausedFrame();
		return FALSE;
	}
	m_paused_frames		= 0;
	// The actor's bones after the tick, as R1's first-person render calculates them (design 2026-12-09-tas-grenade-stable,
	// A4, round 2 ruling 3): here the tick's updates and the parallel work are done and the frame's render would follow. Only
	// in a live world on R1; a frozen world, the Verify live run (eStateLive, its own render does it) and R2 are untouched.
	ViewLiveBones();
	SimRandomSeed();
	ApplyJumpSummaries();
	// A run that a second difference ended (PushSample) stands in Edit.
	if (m_state == eStateEdit)
		return FALSE;
	SelftestAfterTick();
	if (m_state == eStateEdit)
		return FALSE;
	if (m_foreign_stop_aid != u32(-1) && m_cursor && m_cursor - 1 == m_foreign_stop_aid && TASReplayerIsRunning())
	{
		// The test aid (SetForeignStop): the replayer's program stops as a console command or a key would stop it.
		m_foreign_stop_aid	= u32(-1);
		Msg					("%s dev stop_program after tick %u", c_log_prefix, m_cursor - 1);
		FlushLog			();
		TASReplayerStop		();
	}
	// A foreign stop is settled on its own tick, before a checkpoint or the target ends the tick: a flag
	// left set would end a later run as "program stopped" at a later tick. A program that runs again (the
	// session's own start over the stopped one) clears it. With the flag set and no program running,
	// CheckHorizon ends the run at one of its first three checks (work range, death, the foreign stop). A
	// checkpoint fallback due for a sample of this tick fires first (CkAfterTick): the horizon would cut the
	// recorded path at a sample a restored world refused, which ruling R3 rules out (minor 3).
	if (m_foreign_stop && TASReplayerIsRunning())
	{
		m_foreign_stop	= false;
		m_foreign_stop_reason.clear	();
	}
	if (m_foreign_stop && !CkFallbackDue() && CheckHorizon())
		return FALSE;
	if (CkAfterTick())
		return FALSE;
	if (m_state == eStatePlaying && m_play_speed > 0.f)
		m_play_due_ms	-= NextTickMs();
	if (TargetReached())
	{
		// The sample of the boundary the run stops at counts once in the wait bookkeeping, as in a run
		// straight through (CountWaitSample); a run that goes on from here at once (a work range that grew:
		// TargetReached continued it to the horizon) decides its horizon on that sample too.
		if (m_state == eStateSimulating && m_target == u32(-1))
			CheckHorizon	();
		else
			CountWaitSample	();
		return FALSE;
	}
	if (CheckHorizon())
		return FALSE;
	CkFresh();
	// Render mode: every simulated tick is a rendered frame.
	if (m_sim_render)
		return FALSE;
	// Play at a speed above 0 runs every tick the wall clock asks for; the safety slice keeps pause and
	// stop answering when a tick costs more than its length.
	if (m_state == eStatePlaying && m_play_speed > 0.f)
		return PlayTickDue() && m_slice.GetElapsed_sec() * 1000.f < c_realtime_slice_ms ? TRUE : FALSE;
	if (m_slice.GetElapsed_sec() * 1000.f >= CkSliceMs())
		return FALSE;
	return TRUE;
}

BOOL CSession::RenderCamera(STASEdRenderCamera& out)
{
	TasFrozenCursorSwapOut	();		// the render draws the editor's pointer
	return ViewRenderCamera(out) ? TRUE : FALSE;
}

void CSession::AfterRender()
{
}

// ---------------------------------------------------------------------------------------------
// The replayer's observer.

void CSession::OnTick(const STASEdTick& tick)
{
	if (m_state == eStateLive)
	{
		// A live run records the dispatch for its samples and ends at the break cell after the sample of
		// this tick (PushLiveSample); the token ticks belong to the predicted path.
		if (m_live_ended)
			return;
		m_tick			= tick;
		m_tick_valid	= true;
		return;
	}
	if (m_state != eStateFirstRun && m_state != eStateSimulating && m_state != eStatePlaying)
		return;
	HoldDispatch		();
	// Cells run on paused frames (a script's pause) belong to no tick's report: the next tick owns them (design 4).
	STASEdTick t		= tick;
	if (m_cursor && m_cursor <= m_path.Size() && m_path.At(m_cursor - 1).cell_end < t.cell_begin)
		t.cell_begin	= m_path.At(m_cursor - 1).cell_end;
	m_tick				= t;
	m_tick_valid		= true;
	// The sample of this tick comes next, so its index is the run's cursor.
	RecordTickTokens	(t, (int)m_cursor);
}

void CSession::OnProgramStopped(BOOL finished)
{
	if (m_state == eStateLive)
	{
		// The sample of this tick comes next.
		if (finished && m_live_finish < 0 && !m_live_ended)
			m_live_finish	= (int)m_live.Size();
		return;
	}
	if (m_state != eStateFirstRun && m_state != eStateSimulating && m_state != eStatePlaying)
		return;
	HoldDispatch		();
	m_program_running	= false;
	// A stop the session did not ask for (a console command, a key, the replayer itself) leaves the run
	// without its program: the prediction ends at this tick (CheckHorizon), never at the time limit.
	if (!finished && !m_own_stop)
	{
		m_foreign_stop	= true;
		m_foreign_stop_reason	= TASEdStopReason();
	}
	// A run that started from a checkpoint before the recorded finish (a changed text) may finish
	// earlier than the recorded path did: the earlier finish is this run's. In a compare run it is
	// provisional until the sample of this tick is accepted (HoldDispatch).
	if (finished && (m_finish_index < 0 || m_finish_index > (int)m_cursor))
		m_finish_index	= (int)m_cursor;
	if (finished)
		ResolveLastCellWait	((int)m_cursor);
}

// The session's own stop of the program: a reset, a live run, the close. OnProgramStopped then knows
// that the session asked for it; any other stop ends the prediction there.
void CSession::StopProgram()
{
	// The real windows of a frozen world close silently first: the stop's releases must not reach an open window (a
	// MOUSE_1 release with Take All pushed would fire it in the middle of a restore).
	TasFrozenWindowsSilentClose	("stop");
	if (!TASReplayerIsRunning()) {
		TASReplayReleaseLevel	();
		return;
	}
	m_own_stop			= true;
	TASReplayerStop		();
	m_own_stop			= false;
}

void CSession::SetForeignStop(u32 tick)
{
	m_foreign_stop_aid	= tick;
}

// A compare run's dispatch writes the token ticks and, when its program ends, the finish before the
// sample of its tick is judged (OnTick and OnProgramStopped come first). Until that sample is accepted,
// pushed or compared equal, they are provisional: a refused sample (a restored world that differs, the
// self-tests' segments, a second difference that ends in STALE) puts back what the recorded path had
// (fix round 4 of Task 12, I-A). m_program_running is not put back: it describes the world, not the path.
void CSession::HoldDispatch()
{
	if (m_held.held && m_held.cursor == m_cursor)
		return;
	m_held.held			= m_compare && m_cursor < m_path.Size();
	if (!m_held.held)
		return;
	m_held.cursor		= m_cursor;
	m_held.finish		= m_finish_index;
	m_held.token_tick	= m_token_tick;
	m_held.token_resolve	= m_token_resolve;
}

void CSession::KeepDispatch()
{
	m_held.held			= false;
}

void CSession::DropDispatch()
{
	// The throws of a refused sample are not the path's (design 2026-11-27-tas-fire-zoom-prediction, 5.1).
	DiscardThrows		();
	const bool held		= m_held.held && m_held.cursor == m_cursor;
	m_held.held			= false;
	if (!held)
		return;
	if (m_finish_index != m_held.finish)
	{
		Msg				("%s the finish at tick %d of a refused sample is dropped: the recorded finish %d stays", c_log_prefix, m_finish_index, m_held.finish);
		FlushLog		();
	}
	m_finish_index		= m_held.finish;
	m_token_tick.swap	(m_held.token_tick);
	m_token_resolve.swap	(m_held.token_resolve);
}

// A wait that is the program's last cell resolves on the tick on which the program finishes.
void CSession::ResolveLastCellWait(int tick)
{
	for (size_t token = 0; token < m_token_wait_cell.size() && token < m_token_resolve.size(); ++token)
		if (m_token_wait_cell[token] >= 0 && u32(m_token_wait_cell[token]) + 1 >= m_cell_token.size()
			&& m_token_tick[token] >= 0 && m_token_resolve[token] < 0)
			m_token_resolve[token] = tick;
}

void CSession::OnSample(const STASTraceRecord& record)
{
	const bool live		= m_state == eStateLive;
	if (m_state != eStateFirstRun && m_state != eStateSimulating && m_state != eStatePlaying && !live)
		return;
	if (live && m_live_ended)
		return;
	// A re-run and a live run start at another absolute tick, step and time: its samples are rebased onto sample 0
	// of the recorded path, so that they compare with it and the path stays one sequence.
	if (live ? !m_live.Size() : !m_cursor)
	{
		m_run_origin	= record;
		if (!m_path.Size())
		{
			m_path_origin.tick		= record.tick;
			m_path_origin.steps		= record.steps;
			m_path_origin.time_ms	= record.time_ms;
		}
	}
	SSample				s;
	ZeroMemory			(&s, sizeof(s));
	s.tick				= m_path_origin.tick + (record.tick - m_run_origin.tick);
	s.steps				= m_path_origin.steps + (record.steps - m_run_origin.steps);
	s.time_ms			= m_path_origin.time_ms + (record.time_ms - m_run_origin.time_ms);
	for (int k = 0; k < 3; ++k)
	{
		s.pos[k]		= record.pos[k];
		s.vel[k]		= record.vel[k];
	}
	s.yaw				= record.yaw;
	s.pitch				= record.pitch;
	s.mstate			= record.mstate;
	s.mstate_wishful	= record.mstate_wishful;
	s.airborne			= record.airborne;
	if (g_actor)
	{
		CPHMovementControl* movement = g_actor->character_physics_support() ? g_actor->character_physics_support()->movement() : 0;
		Fvector			body;
		body.set		(record.pos[0], record.pos[1], record.pos[2]);
		if (movement && movement->PHCharacter())
			movement->GetCharacterPosition(body);
		s.body[0] = body.x; s.body[1] = body.y; s.body[2] = body.z;
		s.health		= g_actor->conditions().GetHealth();
		s.power			= g_actor->conditions().GetPower();
		// E1 (plan 2026-12-03-tas-loot-live-vs-true): the judge's inventory fields, read the same way in the prediction
		// and in the live run (TasEventLog.h's pure hashes, the event log's cond line).
		const CInventory& inv	= g_actor->inventory();
		s.weight		= inv.TotalWeight();
		s.items			= (unsigned)inv.m_all.size();
		s.belt			= (unsigned)inv.m_belt.size();
		s.inv_hash		= TasEventInventoryHash(inv);
		s.bag			= TasEventBagHash(inv);
	}
	// What the frozen world noticed since the last sample, that is during the tick before.
	STasEdTickWorld		world;
	TasEdWorldTakeTick	(world);
	s.contact			= world.contact;
	s.notices			= world.notices;
	// The throws of that tick and the frozen world's stop request, provisional until the sample is decided
	// (PushSample: CommitThrows, KeepRecordedThrows, DiscardThrows).
	TakeTickThrows		(world);
	if (m_tick_valid && m_tick.tick == record.tick)
	{
		s.cell_begin	= m_tick.cell_begin;
		s.cell_end		= m_tick.cell_end;
		s.wait_kind		= m_tick.wait_kind;
	}
	// The pulses OnFrozenPulse left out since the last sample (a live run has none: its world is not frozen).
	if (!live)
	{
		// The event log's per-tick cond line of the prediction (tas_event_log; the live and the true run get it from the
		// engine's per-tick hook at the same point of the frame), with the sample's index as its script tick.
		TasEventCondAt	((int)m_cursor);
		s.notices		|= m_item_notices;
		s.item			= m_item_opcode;
		ClearItemNotes	();
		// W1 (plan 2026-12-03-tas-loot-live-vs-true): the shells the frozen world joined so far (touched or moved by the
		// prediction) are objects the start world lists.
		const xr_vector<STasEdJoined>& joined	= TasEdPhysJoined();
		for (u32 j = 0; j < (u32)joined.size(); ++j)
			NoteStartUsed(joined[j].id);
	}
	if (live)
	{
		// A live run that is only compared keeps its throws apart from the path's, with the flight track of each
		// thrown object (design 5.6).
		TakeLiveThrows	((u32)m_live.Size());
		PushLiveSample	(s);
	}
	else
		PushSample		(s);
}

// A pause the script made (a pause pulse, or the menu mirror): not the one of an inactive window (OnAppDeactivate) or the
// real main menu, which keep the Hold frames, nor the change-level box mirror, whose pending answer keeps the tick loop
// running (device.cpp:368).
static bool ScriptPauseNow()
{
	return Device.Paused() && Device.b_is_Active && !TASLevelChangePending() && !(MainMenu() && MainMenu()->IsActive());
}

bool CSession::ScriptPause() const
{
	return ScriptPauseNow();
}

// What a restore, a reload and the session's end do about the script's pause: the menu mirror closes and a pause the
// script made is lifted, so that the world they start from runs (design 4). A free function, as StateRestore is no
// member of the session. A pause of the window or the real main menu is not touched.
void TasEdReleaseProgramPause()
{
	TasMainMenuMirror(false);
	// The loot window mirror closes with them (design 2026-12-01-tas-corpse-use-prediction, 1): no checkpoint holds it open.
	TasLootMirrorClose("reset");
	// So do the real loot and inventory windows of a frozen world (tas_editor_predict_loot), before any state is written
	// and without sending their infos (TasFrozenWindows.cpp).
	TasFrozenWindowsSilentClose("reset");
	if (ScriptPauseNow())
		Device.Pause(FALSE, TRUE, TRUE, "tas_editor_release");
}

void CSession::ReleaseProgramPause()
{
	TasEdReleaseProgramPause();
}

// A frame on which no tick ran under the script's pause (AfterTick). The notes of the paused span still pending go on
// the last sample before the run ends, as the next tick's sample would have carried them.
void CSession::PausedFrame()
{
	++m_paused_frames;
	if (!m_cursor || !m_path.Size())
		return;
	// The next tick starts from the same random sequence, however many paused frames came before it.
	SimRandomSeed			();
	const u32 last			= m_cursor - 1;
	auto put_notes			= [&]()
	{
		// A compare run ending here drops the recorded samples after its last one, with what FinishRun drops with them:
		// the checkpoints beyond and the verification made for the longer path. The notes go on afterwards.
		if (last + 1 < (u32)m_path.Size())
		{
			TruncateFrom	(m_cursor);
			CkDropFrom		(m_cursor);
			if (m_live_valid && m_live.Size())
			{
				m_status.verify		= eVerifyNever;
				m_status.verify_tick	= u32(-1);
				m_status.verify_reason[0]	= 0;
				m_rejudge_due		= true;
				Msg					("%s verify=NEVER until the horizon: the path is shortened to tick %u", c_log_prefix, last);
				FlushLog			();
			}
		}
		// The path hands out its samples read-only: the last one is taken out, changed and put back. The notes an
		// earlier run put there (m_end_*) go first: the sample holds only the notes of this run's end. What is added
		// is remembered: a later compare run builds this sample without it.
		SSample s			= m_path.At(last);
		const bool had_end	= m_end_index == last && (m_end_notices || m_end_item);
		if (had_end)
		{
			s.notices		&= ~m_end_notices;
			if (m_end_item)
				s.item		= m_end_item_was;
		}
		m_end_index			= last;
		m_end_notices		= 0;
		m_end_item			= false;
		m_end_item_was	= 0;
		if (m_item_notices | m_item_opcode)
		{
			m_end_notices	= m_item_notices & ~s.notices;
			// The first unvouching pulse names the sample, ahead of a no-effect one that stands there (design 7).
			if (m_item_opcode && (!s.item || ((m_item_notices & eNoticeItemNotRun) && !(s.notices & eNoticeItemNotRun))))
			{
				m_end_item_was	= s.item;
				s.item		= m_item_opcode;
				m_end_item	= true;
			}
			s.notices		|= m_item_notices;
		}
		else if (!had_end)
			return;
		m_path.Truncate		(last);
		m_path.Push			(s);
		++m_path_revision;
		// What the path says is derived again: the sample may have lost notes.
		RederiveNotices		();
		ClearItemNotes		();
	};
	// The cells run on the paused frames get no tick of their own: the next tick would have taken them (OnTick),
	// and none comes. Their node ticks stay unset and the last sample's cell range leaves them out.
	if (m_foreign_stop && !m_program_running)
	{
		put_notes			();
		FinishForeignStop	(last);
		return;
	}
	if (!m_program_running)
	{
		// A program that finished after the last tick (on a paused frame) has its finish and last-cell resolves moved onto
		// the last sample, so that put_notes' truncation keeps them; a finish on the pause tick is already there.
		if (m_finish_index >= 0 && (u32)m_finish_index >= m_cursor)
			m_finish_index	= (int)m_cursor - 1;
		for (size_t t = 0; t < m_token_resolve.size(); ++t)
			if (m_token_resolve[t] >= 0 && (u32)m_token_resolve[t] >= m_cursor)
				m_token_resolve[t]	= (int)m_cursor - 1;
		put_notes			();
		FinishRun			(eHorizonStall, last, std::string("the script ends while the game is paused"));
		return;
	}
	// The break cell is reached on a paused frame too (a cell that needs no tick); the item ends the run, as on a tick.
	if (TASEdAtBreakCell())
	{
		put_notes			();
		FinishRun			(eHorizonItem, last, m_break_reason);
		return;
	}
	if (m_paused_frames >= PausedStallFrames(g_tas_editor_stall_seconds, TASLockstepTickMs()))
	{
		put_notes			();
		FinishRun			(eHorizonStall, last, std::string("the game stays paused"));
	}
}

// The run ends because the program was stopped from outside. The replayer's own stop names its reason (a lift token
// that cannot go on, ruling S-62).
void CSession::FinishForeignStop(u32 last)
{
	if (!m_foreign_stop_reason.empty())
	{
		const std::string own	= m_foreign_stop_reason;
		FinishRun			(eHorizonStall, last, own);
		return;
	}
	string64				reason;
	sprintf_s				(reason, sizeof(reason), "program stopped at tick %u", last);
	FinishRun				(eHorizonStall, last, std::string(reason));
}

// A frame of a live run on which no tick ran under the script's pause (AfterLiveTick). A paused game makes no samples,
// so PushLiveSample cannot end the run there; it ends as the prediction does in a paused span (PausedFrame; design
// 2026-11-25-tas-pulses-keep-prediction, 10).
void CSession::LivePausedFrame()
{
	++m_paused_frames;
	// A finish earlier than the last sample ran into the tail, where only a pause the script did not make can stand:
	// the stall decides there.
	const bool finished		= LiveFinishedInPause(m_live_finish, m_live.Size());
	const bool at_break		= TASEdAtBreakCell() ? true : false;
	switch (LivePausedEnd(finished, at_break, m_paused_frames, PausedStallFrames(g_tas_editor_stall_seconds, TASLockstepTickMs())))
	{
	case eLivePausedScriptEnds:
		// A finish on a paused frame goes onto the last sample, as PausedFrame moves m_finish_index.
		if (m_live.Size() && (size_t)m_live_finish >= m_live.Size())
			m_live_finish	= (int)m_live.Size() - 1;
		EndLive				("the script ends while the game is paused");
		m_live_end_kind		= eLiveEndScript;
		break;
	case eLivePausedBreak:
		EndLive				("stopped before '" + m_break_reason + "'");
		m_live_end_kind		= eLiveEndBreak;
		break;
	case eLivePausedStall:
		EndLive				("the game stays paused");
		// A stall is a timeout, not a difference seen: judged like a stop by request (JudgeLiveRun compares the
		// covered ticks; at the prediction's length it still verifies to the horizon).
		m_live_end_kind		= eLiveEndRequest;
		break;
	default:
		break;
	}
}

// What the path says about its notices, derived again from the samples.
void CSession::RederiveNotices()
{
	m_notices_all			= 0;
	m_first_notice			= -1;
	m_status.unvouched_from	= u32(-1);
	for (u32 i = 0; i < (u32)m_path.Size(); ++i)
	{
		const u32 notices	= m_path.At(i).notices;
		m_notices_all		|= notices;
		if (notices && m_first_notice < 0)
			m_first_notice	= (int)i;
		if ((notices & c_unvouching_notices) && m_status.unvouched_from == u32(-1))
			m_status.unvouched_from = i;
	}
}

// A run goes on past the sample m_end_index (a compare run that matched there, or a work range that grew over kept
// samples): the end notes were of the run that stopped there. They come off the sample, which is the path's last one;
// a run that ends paused there again adds them back (PausedFrame).
void CSession::StripEndNotes()
{
	if (m_end_index == u32(-1))
		return;
	if (m_end_index + 1 == (u32)m_path.Size() && (m_end_notices || m_end_item))
	{
		SSample s			= m_path.At(m_end_index);
		s.notices			&= ~m_end_notices;
		if (m_end_item)
			s.item			= m_end_item_was;
		m_path.Truncate		(m_end_index);
		m_path.Push			(s);
		++m_path_revision;
		RederiveNotices		();
	}
	ClearEndNotes			();
}

void CSession::ClearEndNotes()
{
	m_end_index		= u32(-1);
	m_end_notices	= 0;
	m_end_item		= false;
	m_end_item_was	= 0;
}

void CSession::ClearItemNotes()
{
	m_item_notices	= 0;
	m_item_opcode	= 0;
}

// A pulse cell of a frozen run, before the replayer dispatches it (design 2026-11-25-tas-pulses-keep-prediction, 3, 6).
// FALSE leaves it out. The notices are collected and put on the next sample (OnSample); the first unvouching pulse of
// the tick names the notice, a no-effect one only when no pulse has been named yet.
BOOL CSession::OnFrozenPulse(int opcode)
{
	SFrozenPulseContext ctx;
	ctx.menu_open		= TasMainMenuMirrorOpen();
	ctx.box_pending		= TASLevelChangePending() != FALSE;
	ctx.paused			= ScriptPause();
	ctx.holder			= g_actor && g_actor->Holder();
	// The spent last grenade the frozen world keeps in its slot, where live's slot is empty (TasEdWorldGrenadeSlotSpent).
	ctx.grenade_spent	= TasEdWorldGrenadeSlotSpent();
	// The loot window mirror (design 2026-12-01-tas-corpse-use-prediction, 3, 6): open, it takes the keys as the window
	// does; a use that would open a corpse's loot window opens it. The target is looked for only for a use.
	ctx.loot_open		= TasLootMirrorOpen();
	u16 loot_owner		= u16(-1);
	ctx.loot_target		= opcode == tasg::opTriggerUse && g_actor && g_actor->TasUseLootsCorpse(loot_owner);
	// tas_editor_predict_drops (design 2026-12-05-tas-drop-prediction, D2): the frozen world runs the actor's drops as
	// live; FrozenPulseRule's row 5 then dispatches the drop key on foot.
	ctx.drops			= TasFrozenDropsActive();
	// tas_editor_predict_reload (design 2026-12-05-tas-reload-prediction, R1, R2): the frozen world runs the actor's
	// weapon reloads as live (only with drops: an emptied box goes through the drop chain); row 5 then dispatches the
	// reload key on foot.
	ctx.reload			= TasFrozenReloadActive();
	// tas_editor_predict_eat (design 2026-12-07-tas-eat-prediction, M1, M2): the frozen world runs the actor's medkit and
	// bandage as live (only with drops: an emptied item goes through the drop chain); row 5 then dispatches them on foot.
	ctx.eat				= TasFrozenEatActive();
	// tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N1, N2): with a grenade in hand the frozen world
	// runs the ammo type key's grenade type switch as live (CGrenade::Action(kWPN_NEXT)); row 5 then dispatches it on foot.
	ctx.nade_type		= TasFrozenGrenadesActive() && g_actor && smart_cast<CGrenade*>(g_actor->inventory().ActiveItem()) != 0;
	// W1 (plan 2026-12-03-tas-loot-live-vs-true): the target of a use (a corpse to loot, a door, a usable) is an object the
	// start world lists.
	if (opcode == tasg::opTriggerUse && g_actor)
	{
		if (ctx.loot_target)
			NoteStartUsed(loot_owner);
		if (g_actor->ObjectWeLookingAt())
			NoteStartUsed(g_actor->ObjectWeLookingAt()->ID());
	}
	u32 bit				= 0;
	int item			= opcode;
	// A1 (plan 2026-12-03-tas-loot-live-vs-true, tas_editor_predict_loot 1): the game's own loot and inventory windows.
	// Without a window, a use that opens a corpse's loot window and the inventory key reach the level as live; while one of
	// them is the level's main input receiver, a pulse reaches the level as live (the window takes the clicks at the frozen
	// game cursor, eats or forwards the keys). Left out: quicksave (no effect), quickload and drop (but D2 below), and with the inventory
	// window (it forwards keys to the actor) medkit, bandage (but M2 below), reload (but R2 below), ammo type (but N2 below) and launcher. A2 (plan step S4): the frozen
	// world runs the windows' transfers and inventory moves as live, so a dispatched pulse gets no notice (today's rule gave
	// the use, the inventory key and the loot window's clicks their notices because nothing moved).
	// D2 (design 2026-12-05-tas-drop-prediction): with tas_editor_predict_drops (TasFrozenDropsActive) the frozen world
	// drops the actor's items as live, so the drop key with the inventory window open is dispatched: the window drops the
	// selected cell and forwards the key to the actor, whose release drops its active item, as live. Only the inventory
	// effect is predicted; the dropped item is parked where its activation left it. In the loot window drop keeps its
	// not-run notice; with the switch 0 drop in the inventory window keeps its not-predicted notice.
	// R2 (design 2026-12-05-tas-reload-prediction): with tas_editor_predict_reload (TasFrozenReloadActive) the frozen world
	// runs the actor's reloads as live, so the reload key with the inventory window open is dispatched: the window
	// forwards it to the actor, as live. With the switch 0 it keeps its not-predicted notice; ammo type (but N2 below) and
	// launcher keep theirs.
	// M2 (design 2026-12-07-tas-eat-prediction): with tas_editor_predict_eat (TasFrozenEatActive) medkit and bandage with
	// the inventory window open are dispatched: the window forwards them to the actor, which eats as live. With the switch
	// 0 they keep their not-predicted notice. In the loot window (it forwards no key: StopAnyMove) they are dispatched as
	// before and do nothing.
	// N2 (design 2026-12-08-tas-grenade-prediction): live, the inventory window forwards the ammo type key to the actor as it
	// forwards reload (CUIInventoryWnd::OnKeyboard takes only drop; CUIDialogWnd::IR_OnKeyboardPress then calls the actor's
	// IR_OnKeyboardPress, since the inventory window's StopAnyMove is false; CInventory::Action hands kWPN_NEXT to the active
	// item). So with a grenade in hand and grenades predicted (ctx.nade_type) it is dispatched, and the grenade type switch
	// runs as on foot; with any other item in hand, or the switch 0, it keeps its not-predicted notice. Launcher keeps its
	// notice. In the loot window it is dispatched as before and does nothing.
	if (TasFrozenWindowsActive() && !ctx.menu_open)
	{
		const int kind	= TasFrozenWindowKind();
		bool dispatch	= false;
		bool not_predicted	= false;
		if (kind == 1 || kind == 2)
		{
			switch (opcode)
			{
			case tasg::opTriggerQuicksave:	bit = eNoticeItemNoEffect; break;
			case tasg::opTriggerQuickload:	bit = eNoticeItemNotRun; break;
			// A5 (plan step S6): the keys the inventory window forwards to the actor are named (bit 25); drop in the loot
			// window keeps today's not-run notice.
			case tasg::opTriggerDrop:
				if (kind == 2)	not_predicted = !ctx.drops;
				else			bit = eNoticeItemNotRun;
				break;
			case tasg::opTriggerReload:
				if (kind == 2)	not_predicted = !ctx.reload;
				break;
			case tasg::opTriggerMedkit: case tasg::opTriggerBandage:
				if (kind == 2)	not_predicted = !ctx.eat;
				break;
			case tasg::opTriggerAmmoType:
				if (kind == 2)	not_predicted = !ctx.nade_type;
				break;
			case tasg::opTriggerLauncher:
				if (kind == 2)	not_predicted = true;
				break;
			default: break;
			}
			if (not_predicted)
			{
				TasEdWorldNotPredicted	("key", PulseKeyword(opcode));
				return FALSE;
			}
			dispatch	= !bit;
		}
		else if (kind == 0 && !ctx.paused && !ctx.box_pending
			&& (opcode == tasg::opTriggerInventory || (opcode == tasg::opTriggerUse && ctx.loot_target)))
			dispatch	= true;
		if (dispatch)
		{
			TasFrozenWindowsWhy	(opcode == tasg::opTriggerUse ? "use" : opcode == tasg::opTriggerEscape ? "escape"
				: opcode == tasg::opTriggerInventory ? "inventory" : "pulse");
		}
		if (dispatch || bit)
		{
			if (bit)
			{
				if (bit == eNoticeItemNotRun ? !(m_item_notices & eNoticeItemNotRun) : !m_item_opcode)
					m_item_opcode	= item;
				m_item_notices	|= bit;
			}
			return dispatch ? TRUE : FALSE;
		}
	}
	switch (FrozenPulseRule(opcode, ctx))
	{
	case eFrozenPulseRun:		return TRUE;
	case eFrozenPulseSwallow:	break;
	case eFrozenPulseNoEffect:	bit = eNoticeItemNoEffect; break;
	case eFrozenPulseUnvouch:	bit = eNoticeItemNotRun; break;
	case eFrozenPulseMenuOpen:	TasMainMenuMirror(true); bit = eNoticeItemNotRun; break;
	case eFrozenPulseMenuClose:	TasMainMenuMirror(false); break;
	case eFrozenPulseLootOpen:	TasLootMirror(true, loot_owner); break;
	case eFrozenPulseLootClose:	TasLootMirrorClose("escape"); break;
	case eFrozenPulseLootClick:
	{
		// Live, the window takes the click (the actor never fires); a click on a corpse that still holds items may
		// move them live, which the frozen world cannot (design 6, 7). While the game is paused the window does not
		// act on the click (CUIDialogWnd::IR_process, no WorkInPause): no notice.
		CObject* owner					= Level().Objects.net_Find(TasLootMirrorOwner());
		CInventoryOwner* inv			= smart_cast<CInventoryOwner*>(owner);
		if (!ctx.paused && inv && !inv->inventory().m_all.empty())
		{
			bit							= c_loot_click_notice;
			item						= opcode == tasg::opTriggerMouse1Click ? kItemLootClick1 : kItemLootClick2;
		}
		break;
	}
	}
	if (bit)
	{
		if (bit == eNoticeItemNotRun ? !(m_item_notices & eNoticeItemNotRun) : !m_item_opcode)
			m_item_opcode	= item;
		m_item_notices		|= bit;
	}
	return FALSE;
}

// A fire or zoom hold pressed while the loot window mirror is open (Level_input.cpp, TasEdLootHoldClick; the game is
// not paused there). Live, the window turns the press of MOUSE_1 or MOUSE_2 into a click at the cursor
// (CUIDialogWnd::IR_OnKeyboardPress), as a mouse1click or mouse2click does (design 2026-12-01-tas-corpse-use-prediction,
// 6): the same notice as LootClick, on the sample of this tick.
void CSession::OnLootHoldClick(bool right)
{
	OnLootClick				(TasLootMirrorOwner(), right);
}

// The loot click's notice for a click in the loot window mirror of owner_id, on the sample of this tick. The real loot
// window of a frozen tick (tas_editor_predict_loot) runs the click's transfer and gets no notice (plan step S4, A2).
void CSession::OnLootClick(u16 owner_id, bool right)
{
	CObject* owner			= g_pGameLevel ? Level().Objects.net_Find(owner_id) : 0;
	CInventoryOwner* inv	= smart_cast<CInventoryOwner*>(owner);
	if (!inv || inv->inventory().m_all.empty())
		return;
	const u32 bit			= c_loot_click_notice;
	if (bit == eNoticeItemNotRun ? !(m_item_notices & eNoticeItemNotRun) : !m_item_opcode)
		m_item_opcode		= right ? kItemLootClick2 : kItemLootClick1;
	m_item_notices			|= bit;
}

void CSession::OnLoadingTitle()
{
	InputCancelDrag(true);
	if (m_state == eStateBooting || m_state == eStateLiveBoot || m_state == eStateClosing)
	{
		if (!m_boot_title_seen && TasEdWorldFrozen())
		{
			// A reload ends the frozen run: the ghost projectiles are torn down (design 2026-11-27-tas-physics-prediction,
			// 4.3; the level's destruction does it again, CLevel::~CLevel).
			TasEdPhysReset();
			TasEdWorldSetFrozen(false);
		}
		m_boot_title_seen	= true;
		return;
	}
	if (m_state != eStateIdle)
		EndSession("session ended: the level was unloaded");
}

void CSession::OnLevelDestroy()
{
	if (m_state == eStateIdle)
		return;
	if ((m_state == eStateBooting || m_state == eStateLiveBoot || m_state == eStateClosing) && m_boot_level_change)
	{
		// The one unload this boot expects (disconnect and start): a second destruction in the same boot
		// (the engine's failed load, which deletes the level and opens the main menu) ends the session.
		m_boot_level_change	= false;
		return;
	}
	EndSession("session ended: the level was unloaded");
}

// ---------------------------------------------------------------------------------------------
// The run.

// A blast of the actor's own explosive on the actor in a live world (TasEdLiveBlastOutcome; design 2026-12-09-tas-grenade-stable,
// A1 to A3). Only a run that pushes samples into the path acts: the first run, a simulation, play. The Verify live run
// (eStateLive, eStateLiveBoot) is never touched: it stays an independent vanilla sample. A run that records the path stores the
// outcome for its cursor and the explosive; a run that compares its samples with the recorded path (m_compare) takes the
// recorded outcome of the same cursor and explosive, or the only one of that cursor when this run has not used it (round 2 ruling 5), so its hit packet is the
// recorded one. With tas_grenade_stable 1 the blast is deterministic: a replay that changes a bit is reported (T4 checks it).
int CSession::LiveBlastOutcome(u16 item, Fvector& centre, float& effect)
{
	if (m_state != eStateFirstRun && m_state != eStateSimulating && m_state != eStatePlaying)
		return 0;
	const float own_effect	= effect;
	const Fvector own_centre	= centre;
	float values[3]			= { centre.x, centre.y, centre.z };
	unsigned fallback		= 0;
	const int answer		= m_live_blasts.Take(m_cursor, item, m_run_serial, m_compare, effect, values, &fallback);
	if (answer == CLiveBlasts::eRecorded)
	{
		Msg					("%s live blast tick=%u item=%u recorded effect=%.6f centre=%.6f %.6f %.6f", c_log_prefix, m_cursor, (u32)item,
							 effect, centre.x, centre.y, centre.z);
		FlushLog			();
		return 1;
	}
	centre.set				(values[0], values[1], values[2]);
	string32				via;
	via[0]					= 0;
	if (answer == CLiveBlasts::eReplayedFallback)
		sprintf_s			(via, sizeof(via), " fallback item=%u", fallback);
	Msg						("%s live blast tick=%u item=%u replayed%s effect=%.6f -> %.6f centre=%.6f %.6f %.6f -> %.6f %.6f %.6f", c_log_prefix,
							 m_cursor, (u32)item, via, own_effect, effect, own_centre.x, own_centre.y, own_centre.z, centre.x, centre.y, centre.z);
	if (g_tas_grenade_stable && (float_bits(own_effect) != float_bits(effect) || float_bits(own_centre.x) != float_bits(centre.x)
		|| float_bits(own_centre.y) != float_bits(centre.y) || float_bits(own_centre.z) != float_bits(centre.z)))
		Msg					("%s warning: live blast at tick %u: the stable blast differs from the recorded one", c_log_prefix, m_cursor);
	FlushLog				();
	return 2;
}

void CSession::ResetRun()
{
	// The path is recorded anew: no live blast of the path before is replayed (design 2026-12-09-tas-grenade-stable, A2), and
	// the value of tas_grenade_stable it is made with is noted here, and only here (S12; never at a takeover that keeps the path).
	m_live_blasts.Clear	();
	m_env_grenade_stable	= g_tas_grenade_stable ? TRUE : FALSE;
	m_env_refused		= -1;
	Msg					("%s grenade stable=%d (tas_grenade_stable)", c_log_prefix, m_env_grenade_stable ? 1 : 0);
	FlushLog			();
	m_path.Clear();
	ClearEndNotes();
	m_bot_jumps.clear();
	ClearThrows();
	++m_path_revision;
	m_cursor			= 0;
	m_compare			= false;
	m_rerun_differs		= u32(-1);
	m_rejudge_due		= false;
	m_return_to			= u32(-1);
	m_extend			= false;
	ZeroMemory			(&m_path_origin, sizeof(m_path_origin));
	m_tick_valid		= false;
	m_program_running	= true;
	m_finish_index		= -1;
	m_held.held			= false;
	m_wait_since		= 0;
	m_wait_ip			= u32(-1);
	m_wait_kind			= -1;
	m_rest_ticks		= 0;
	m_notices_all		= 0;
	m_first_notice		= -1;
	m_playhead			= 0;
	ZeroMemory			(&m_status, sizeof(m_status));
	m_status.status		= eStatusSimulating;
	m_status.horizon	= eHorizonNone;
	m_status.unvouched_from	= u32(-1);
	m_status.verify		= eVerifyNever;
	m_status.verify_tick	= u32(-1);
	m_token_tick.assign	(m_token_text.size(), -1);
	m_token_resolve.assign	(m_token_text.size(), -1);
	Changed				();
}

// Compiles Text() as the replayer compiles the file, and sets the break cell at the first item the
// frozen world cannot execute truthfully, or for a live run at the first item a live run must not
// execute (spec F14).
bool CSession::PrepareProgram(bool live)
{
	if (m_program)
		TASEdReleaseProgram(m_program);
	LPCSTR file_name		= strrchr(m_info.script_path, '\\');
	m_program				= TASEdCompileText(m_text.data(), (u32)m_text.size(), file_name ? file_name + 1 : m_info.script_path);
	if (!m_program)
		return false;

	const u32 cells			= TASEdProgramCellCount(m_program);
	m_cell_token.assign		(cells, -1);
	for (u32 i = 0; i < cells; ++i)
	{
		int opcode = 0, token = -1;
		float value = 0.f;
		TASEdProgramCell	(m_program, i, opcode, value, token);
		m_cell_token[i]		= token;
	}
	// The last cell of every wait token (the nodes).
	m_token_wait_cell.assign	(m_token_text.size(), -1);
	for (size_t n = 0; n < m_node_token.size(); ++n)
	{
		const int token		= m_node_token[n];
		for (u32 i = 0; i < cells; ++i)
			if (m_cell_token[i] == token && token >= 0 && token < (int)m_token_wait_cell.size())
				m_token_wait_cell[token]	= (int)i;
	}
	if (m_token_resolve.size() != m_token_text.size())
		m_token_resolve.assign	(m_token_text.size(), -1);
	SetBreakCell			(live, 0);
	return true;
}

// The break cell of m_program: the first item from cell from on that the frozen world cannot execute
// truthfully, or for a live run that a live run must not execute (core/TasEdHorizon.h). One derivation
// for the start of every run (PrepareProgram) and for the frozen part of an advanced world, which starts
// at the cell the program stood at on the epoch (TasEdAdvance.cpp).
void CSession::SetBreakCell(bool live, u32 from)
{
	tasg::SProgram			program;
	const u32 cells			= TASEdProgramCellCount(m_program);
	for (u32 i = 0; i < cells; ++i)
	{
		int opcode = 0, token = -1;
		float value = 0.f;
		TASEdProgramCell	(m_program, i, opcode, value, token);
		tasg::SCell			cell;
		cell.opcode			= opcode;
		cell.value			= value;
		program.cells.push_back(cell);
	}
	const u32 consoles		= TASEdProgramConsoleCount(m_program);
	for (u32 i = 0; i < consoles; ++i)
	{
		LPCSTR text			= TASEdProgramConsole(m_program, i);
		program.console_commands.push_back(text ? text : "");
	}
	const int stop			= FirstStopCell(program, live, m_break_reason, from);
	m_break_cell			= stop < 0 ? u32(-1) : u32(stop);
	TASEdSetBreakCell		(m_break_cell);
}

void CSession::PushSample(const SSample& sample_in)
{
	const SSample sample	= live_blast_hit_mark(sample_in, m_cursor);
	if (CkPushSample())
	{
		KeepDispatch			();     // taken as recorded data (a preview window before its tick)
		DiscardThrows			();     // with the recorded sample's throws
		return;
	}
	if (m_cursor < m_path.Size())
	{
		if (m_compare)
		{
			// The end-of-run notes of the paused span are no part of the sample a run builds at its tick.
			SSample recorded	= m_path.At(m_cursor);
			if (m_end_index == m_cursor)
			{
				recorded.notices	&= ~m_end_notices;
				if (m_end_item)
					recorded.item	= m_end_item_was;
			}
			LPCSTR field		= SampleDifference(recorded, sample);
			if (!field)
			{
				KeepDispatch	();
				KeepRecordedThrows	(m_cursor);
				CkVouch			();     // a reloaded world agrees: the sample is no longer a prediction from a checkpoint (I-B)
				m_playhead		= m_cursor++;
				Changed			();
				ApplyPerturb	(m_playhead);
				return;
			}
			if ((m_selftest && SelftestSampleDiffers(field)) || CkSampleDiffers(field))
			{
				DropDispatch	();     // refused: the recorded path keeps its finish (I-A)
				return;
			}
			// A sample predicted from a checkpoint that this reload does not reproduce is a checkpoint
			// mismatch (counted there, ruling R5), not a re-run difference; it is replaced all the same.
			const bool predicted	= CkPredictionDiffers(field);
			if (!predicted)
				Msg				("%s warning: re-run differs at tick %u field %s", c_log_prefix, m_cursor, field);
			FlushLog			();
			if (!predicted && (m_rerun_differs == u32(-1) || m_cursor < m_rerun_differs))
				m_rerun_differs	= m_cursor;
			if (m_after_difference && !predicted)
			{
				// A second difference in the same request: the simulation is not reproducible. The session
				// stops here, in Edit at the last agreeing tick, and never reloads again on its own. The
				// sample is not pushed: the recorded path keeps its finish.
				DropDispatch	();
				m_after_difference	= false;
				m_compare		= false;
				m_rerun			= false;
				m_target		= u32(-1);
				m_return_to		= u32(-1);
				m_extend		= false;
				m_state			= eStateEdit;
				m_playhead		= m_cursor ? m_cursor - 1 : 0;
				m_status.status	= eStatusStale;
				sprintf_s		(m_status.reason, sizeof(m_status.reason), "the simulation was not reproducible at tick %u", m_cursor);
				// A play request that waited for this run goes with it: nothing reloads again on its own (C-M4).
				m_req_play		= false;
				// The refused sample's tick runs after it: the world stands one tick past the cursor. At sample
				// 0 the cursor counts that tick, so that the actor is not taken for standing at the playhead
				// (C-M12). For a later sample the cursor stays: the playhead is the tick before it, and the
				// world "one past the playhead" is what WorldAtPlayhead answers TRUE for, so the first-person
				// view's lazy return seeks nowhere and the stop stays final (fix round 1 of Task 15).
				if (!m_cursor)
					++m_cursor;
				Changed			();
				Msg				("%s stale: %s", c_log_prefix, m_status.reason);
				FlushLog		();
				return;
			}
			// The recorded samples from this tick on are replaced: the run goes on to the horizon and
			// returns to its target afterwards, once.
			m_compare			= false;
			if (m_target != u32(-1) && !predicted)
				m_return_to		= m_target;
			m_target			= u32(-1);
			if (m_state == eStatePlaying)
				m_state			= eStateSimulating;
			m_status.status		= eStatusSimulating;
			// The verification was made against the samples that are replaced now: it says nothing until
			// the kept live run is judged again against the new path, at this run's horizon (FinishRun).
			m_status.verify		= eVerifyNever;
			m_status.verify_tick	= u32(-1);
			m_status.verify_reason[0]	= 0;
			m_rejudge_due		= true;
			Msg					("%s verify=NEVER until the horizon: the path is replaced from tick %u", c_log_prefix, m_cursor);
			FlushLog			();
		}
		// The bookkeeping of this tick's dispatch was done before its sample arrived (OnTick and
		// OnProgramStopped come first): the replacement keeps it.
		KeepDispatch			();
		const int finish		= m_finish_index;
		// The live blasts recorded for this tick by another run go; this run's own (made in the frame before this sample)
		// belong to the samples it records now (design 2026-12-09-tas-grenade-stable, A2). TruncateFrom drops those after it.
		m_live_blasts.DropForeignAt	(m_cursor, m_run_serial);
		TruncateFrom			(m_cursor);
		if (m_tick_valid)
			RecordTickTokens	(m_tick, (int)m_cursor);
		// A finish recorded at this index by the replaced path is this run's only when the program
		// finished in this tick's dispatch, that is when it no longer runs.
		if (finish == (int)m_cursor && !m_program_running)
		{
			m_finish_index		= finish;
			// A wait that is the program's last cell resolved on this tick too (OnProgramStopped).
			ResolveLastCellWait	(finish);
		}
	}
	KeepDispatch			();
	StripEndNotes			();
	const u32 index			= (u32)m_path.Size();
	// After TruncateFrom: the throws of the replaced samples are gone, this sample's take its index.
	CommitThrows			(index);
	++m_cursor;
	m_path.Push				(CkProvenance(sample));     // ruling R2: the provenance bit of a sample recorded in a restored world
	++m_path_revision;
	m_notices_all			|= sample.notices;
	if (sample.notices && m_first_notice < 0)
		m_first_notice		= (int)index;
	if ((sample.notices & c_unvouching_notices) && m_status.unvouched_from == u32(-1))
		m_status.unvouched_from = index;
	m_playhead				= index;
	Changed					();
	ApplyPerturb			(index);
}

// The test aid of the dev host: the actor's camera yaw is turned after the sample of the chosen tick.
void CSession::ApplyPerturb(u32 index)
{
	ApplyLift				(index);
	if (index != m_perturb_tick || !g_actor)
		return;
	++m_perturb_count;
	const float turn		= m_perturb_every ? 0.001f * float(m_perturb_count) : 0.001f;
	if (!m_perturb_every)
		m_perturb_tick		= u32(-1);
	g_actor->set_camera_yaw	(g_actor->get_camera_yaw() + turn);
	Msg						("%s perturbed tick=%u yaw+%.3f", c_log_prefix, index, turn);
	FlushLog				();
}

// A sample of a live run. The perturbation of the test aid is applied after the sample of its
// tick, so the first sample it can change is the next one. The run ends when the program finished
// and the tail passed, and after the sample of the tick whose dispatch stopped before the break cell,
// as the predicted run does (CheckHorizon). A paused game makes no samples: LivePausedFrame ends the run there.
void CSession::PushLiveSample(const SSample& sample)
{
	const u32 index			= (u32)m_live.Size();
	m_live.Push				(sample);
	Changed					();
	ApplyPerturb			(index);
	if (sample.wait_kind == 7 && m_tick_valid && m_tick.running)
	{
		EndLive				("stopped before '" + m_break_reason + "'");
		m_live_end_kind		= eLiveEndBreak;
	}
	else if (m_live_finish >= 0 && (size_t)m_live_finish < m_live.Size()
		&& sample.time_ms - m_live.At(m_live_finish).time_ms >= c_tail_ms)
		EndLive				("script finished");
	else if (g_actor && !g_actor->g_Alive())
	{
		// A live run always ends: at the actor's death it is judged over the ticks it covered.
		char				reason[64];
		sprintf_s			(reason, sizeof(reason), "the actor died at tick %u", index);
		EndLive				(reason);
		m_live_end_kind		= eLiveEndDeath;
	}
	else if (m_path.Size() && index >= (u32)m_path.Size() - 1 + c_past_prediction_ticks)
	{
		// ... and when it ran far past the prediction's last tick without an end of its own.
		EndLive				("ran past the prediction");
		m_live_end_kind		= eLiveEndPast;
	}
}

// Bit 0 of the flags marks the ticks on which the strafebot steered; the bot reports a jump when it
// ends, so the samples of that jump are marked afterwards.
void CSession::ApplyJumpSummaries()
{
	SStrafebotJumpSummary	summary;
	while (StrafebotTakeJumpSummary(summary))
	{
		// The bot counts absolute ticks of this run; the path counts them from its own sample 0.
		const u64 shift			= m_path_origin.tick - m_run_origin.tick;
		summary.tick_start		+= shift;
		summary.tick_end		+= shift;
		if (!m_path.Size() || summary.tick_end < m_path.At(0).tick)
			continue;
		const u64 first_tick	= m_path.At(0).tick;
		const u64 from			= summary.tick_start > first_tick ? summary.tick_start : first_tick;
		const size_t begin		= (size_t)(from - first_tick);
		if (begin >= m_path.Size())
			continue;
		// The bot's own values are kept for the Jumps view (spec 13); a jump run again (a re-run, a run from
		// a checkpoint) replaces the summary of the same first tick.
		SBotJump				bot;
		bot.index_start			= (u32)begin;
		bot.index_end			= (u32)(summary.tick_end - first_tick);
		bot.side				= summary.side;
		bot.kicks				= summary.kicks;
		bot.mismatches			= summary.mismatches;
		bot.max_velocity_error	= summary.max_velocity_error;
		size_t at				= 0;
		while (at < m_bot_jumps.size() && m_bot_jumps[at].index_start < bot.index_start)
			++at;
		if (at < m_bot_jumps.size() && m_bot_jumps[at].index_start == bot.index_start)
			m_bot_jumps[at]		= bot;
		else
			m_bot_jumps.insert	(m_bot_jumps.begin() + at, bot);
		std::vector<SSample>	tail;
		for (size_t i = begin; i < m_path.Size(); ++i)
			tail.push_back		(m_path.At(i));
		m_path.Truncate			(begin);
		for (size_t i = 0; i < tail.size(); ++i)
		{
			if (tail[i].tick >= summary.tick_start && tail[i].tick <= summary.tick_end)
				tail[i].flags	|= 1u;
			m_path.Push			(tail[i]);
		}
		++m_path_revision;
		Changed					();
	}
}

std::string CSession::WaitTokenText() const
{
	const u32 cell			= m_tick.ip ? m_tick.ip - 1 : 0;
	const int token			= cell < m_cell_token.size() ? m_cell_token[cell] : -1;
	return token >= 0 && token < (int)m_token_text.size() ? m_token_text[token] : std::string("?");
}

// The reason of a stall at a levelchange(1) gate (Ruling T): the frozen world leaves the gate waiting at the
// approximate contact, because only the true run's body sphere decides a Yes. The reason names the approximate
// approved mark when the path has one, so that "Time to end" and the log say what the prediction waits for.
// Any other wait keeps the generic reason it was given.
std::string CSession::LevelChangeStallReason(const std::string& generic) const
{
	if (!(m_tick_valid && m_tick.running && m_tick.wait_kind == 19))
		return generic;
	// The gate is a Yes gate by the grammar's own classification, so that levelchange(), levelchange(1.0) and
	// levelchange(+1) count as well as levelchange(1).
	const tasg::STokenInfo info = tasg::Classify(WaitTokenText());
	if (!(info.kind == tasg::eTokWait && info.opcode == tasg::opWaitLevelChange && info.value == 1.f))
		return generic;
	for (size_t i = 0; i < m_path.Size(); ++i)
	{
		const SSample& s = m_path.At(i);
		if ((s.notices & kNoticeLevelChangeApproved) && !(s.notices & kNoticeLevelChangeExact))
		{
			char text[96];
			sprintf_s		(text, sizeof(text), "levelchange(1) waits for the true touch (approximate contact at tick %u)", (u32)i);
			return text;
		}
	}
	return "levelchange(1) waits for a changer touch";
}

// The wait bookkeeping of the stall horizon for the last sample: since which sample the current wait is
// pending, and how many samples in a row the actor rested in it. Every sample counts exactly once, before
// any horizon decides on it: in CheckHorizon, and on a boundary at which the run stops at its target
// (AfterTick), so that a path that was stopped and continued, or that grows after a work-range end,
// finds the horizon a run straight through finds (M2 of fix round 2, ruled in fix round 4 of Task 12).
void CSession::CountWaitSample()
{
	const size_t count		= m_cursor;
	if (!count || count > m_path.Size())
		return;
	const u32 last			= (u32)count - 1;
	const SSample& s		= m_path.At(last);
	if (m_tick_valid && m_tick.running && TASEdIsWaitKind(m_tick.wait_kind))
	{
		if (m_tick.ip != m_wait_ip || m_tick.wait_kind != m_wait_kind)
		{
			m_wait_ip		= m_tick.ip;
			m_wait_kind		= m_tick.wait_kind;
			m_wait_since	= last;
			m_rest_ticks	= 0;
		}
		const bool timer	= m_tick.wait_kind == 1 || m_tick.wait_kind == 2;
		if (!timer && last > 0 && same_motion(s, m_path.At(last - 1)) && s.cell_begin == s.cell_end)
			++m_rest_ticks;
		else
			m_rest_ticks	= 0;
	}
	else
	{
		m_wait_ip			= u32(-1);
		m_wait_kind			= -1;
		m_rest_ticks		= 0;
	}
}

// The horizon of spec 7.6, after every tick: the end of the program and its tail, the break cell,
// the actor's death, a stalled wait, the hard limit.
bool CSession::CheckHorizon()
{
	const size_t count		= m_cursor;
	if (!count)
		return false;
	const u32 last			= (u32)count - 1;
	const SSample& s		= m_path.At(last);
	const SSample& origin	= m_path.At(0);
	CountWaitSample			();

	if (m_limit != u32(-1) && last >= m_limit)
	{
		FinishRun			(eHorizonLimit, last, std::string("work range ends here"));
		return true;
	}
	// The actor's death ends the run also in the tail after the program's end. A death while the replayer's lift watch
	// holds a lift on ends it as the live replay does, as a stall named "lift: the actor died" (design
	// 2026-12-04-tas-elevator-optimizations, 9): in the frozen world the kill is only a notice (CEntity::Hit keeps the
	// health), so the watch never sees the death and never stops the program itself. A death on a tick where the
	// replayer stopped with its own reason ends with that reason, as a foreign stop does below.
	if ((s.notices & eNoticeDeath) && TASEdLiftOn())
	{
		FinishRun			(eHorizonStall, last, std::string("lift: the actor died"));
		return true;
	}
	if ((s.notices & eNoticeDeath) && m_foreign_stop && !m_foreign_stop_reason.empty() && !TASReplayerIsRunning())
	{
		FinishForeignStop	(last);
		return true;
	}
	if (s.notices & eNoticeDeath)
	{
		FinishRun			(eHorizonDeath, last, std::string("the actor dies"));
		return true;
	}
	// A program that runs again is the session's own, started over the stopped one (an armed start, whose
	// start stops what ran before): only a run left without a program ends here.
	if (m_foreign_stop && TASReplayerIsRunning())
	{
		m_foreign_stop		= false;
		m_foreign_stop_reason.clear	();
	}
	if (m_foreign_stop)
	{
		FinishForeignStop	(last);
		return true;
	}
	// The frozen world asked to end the run (TasEdWorldStopRun: the last grenade of its section was thrown, and the
	// live game changes the item in hand there): an item horizon on the sample of that tick, as at the break cell. It
	// comes before the program's end, whose tail would run on with a world that no longer matches the live one.
	if (m_stop_index != u32(-1) && m_stop_index <= last)
	{
		const std::string reason	= m_stop_reason;
		FinishRun			(eHorizonItem, last, reason);
		return true;
	}
	if (m_finish_index >= 0 && (size_t)m_finish_index < count)
	{
		const u32 finish	= (u32)m_finish_index < count ? m_path.At(m_finish_index).time_ms : s.time_ms;
		if (s.time_ms - finish >= c_tail_ms)
		{
			FinishRun		(eHorizonEnd, last, std::string());
			return true;
		}
		return false;
	}
	if (m_tick_valid && m_tick.running && m_tick.wait_kind == 7)
	{
		FinishRun			(eHorizonItem, last, m_break_reason);
		return true;
	}
	if (m_tick_valid && m_tick.running && TASEdIsWaitKind(m_tick.wait_kind))
	{
		const u32 pending_ms	= s.time_ms - m_path.At(m_wait_since).time_ms;
		if (pending_ms >= u32(g_tas_editor_stall_seconds) * 1000)
		{
			FinishRun		(eHorizonStall, last, LevelChangeStallReason("wait '" + WaitTokenText() + "' did not resolve"));
			return true;
		}
		if (m_rest_ticks >= c_rest_ticks)
		{
			FinishRun		(eHorizonStall, last, LevelChangeStallReason("the actor is at rest and '" + WaitTokenText() + "' cannot resolve"));
			return true;
		}
	}
	if (s.time_ms - origin.time_ms >= c_limit_ms)
	{
		FinishRun			(eHorizonLimit, last, std::string("30 minutes of script time"));
		return true;
	}
	return false;
}

void CSession::FinishRun(EHorizon horizon, u32 tick, const std::string& reason)
{
	m_state					= eStateEdit;
	m_foreign_stop			= false;
	m_foreign_stop_reason.clear	();
	// A horizon at the work-range end never drops samples: what lies beyond the limit stays valid
	// (with a changed text the path was recorded anew at the takeover, so nothing older lies there),
	// and a work range that grows again compares the re-run samples with the kept ones (a verification
	// under the work range drops them, so that its verdict names the path it judged: CompareLive). Every other
	// horizon before the end of the path shortens it, and a kept live run is judged again at this
	// horizon, as after a replacement (PushSample).
	const bool work_range	= horizon == eHorizonLimit && m_limit != u32(-1) && tick >= m_limit;
	if (m_path.Size() > m_cursor && !work_range)
	{
		// With what was derived from the dropped samples: the finish, the token ticks, the notices (C-M13).
		TruncateFrom		(m_cursor);
		CkDropFrom			(m_cursor);		// the checkpoints beyond the new end describe samples that are gone (minor 10)
		if (m_live_valid && m_live.Size())
		{
			m_status.verify		= eVerifyNever;
			m_status.verify_tick	= u32(-1);
			m_status.verify_reason[0]	= 0;
			m_rejudge_due		= true;
			Msg					("%s verify=NEVER until the horizon: the path is shortened to tick %u", c_log_prefix, tick);
			FlushLog			();
		}
	}
	m_playhead				= m_cursor - 1;
	m_status.horizon		= horizon;
	m_status.tick			= tick;
	m_known_horizon			= tick;
	m_after_difference		= false;
	m_limit_moved			= false;     // this horizon was found under the work range as it is now
	// A text the user gave and the replayer refused keeps the status STALE with its reason. The reason
	// of an item horizon holds a whole console cell of the script, of any length: it is cut to the field.
	if (!m_text_refused)
	{
		m_status.status		= horizon == eHorizonEnd ? eStatusPredicted : eStatusPredictedTo;
		strncpy_s			(m_status.reason, sizeof(m_status.reason), reason.c_str(), _TRUNCATE);
	}
	else
	{
		m_status.status		= eStatusStale;
		strcpy_s			(m_status.reason, sizeof(m_status.reason), c_refused_text_reason);
	}
	Changed					();
	Msg						("%s predicted ticks=%u horizon_tick=%u", c_log_prefix, (u32)m_path.Size(), tick);
	FlushLog				();
	// This run replaced samples (PushSample) or shortened the path (above): the kept live run is judged
	// again against the new path; with none kept the verification stays NEVER.
	if (m_rejudge_due)
	{
		m_rejudge_due		= false;
		if (m_live_valid && m_live.Size())
			CompareLive		();
	}
	ContinueAfterHorizon	();
	CkAfterHorizon			();
}

bool CSession::ExportTrace(LPCSTR name, bool live, string256& out_error)
{
	out_error[0]			= 0;
	if (live && (!m_live_valid || !m_live.Size()))
	{
		strcpy_s			(out_error, sizeof(out_error), "there is no live run");
		return false;
	}
	if (!live && !m_path.Size())
	{
		strcpy_s			(out_error, sizeof(out_error), "there is no predicted path");
		return false;
	}
	const CPath& path		= live ? m_live : m_path;
	const int finish		= live ? m_live_finish : m_finish_index;
	const u32 count			= finish >= 0 && (size_t)finish <= path.Size() ? (u32)finish : (u32)path.Size();
	xr_vector<STASTraceRecord>	records;
	records.resize			(count ? count : 1);
	for (u32 i = 0; i < count; ++i)
	{
		const SSample& s	= path.At(i);
		STASTraceRecord& r	= records[i];
		r.tick				= s.tick;
		r.steps				= s.steps;
		r.time_ms			= s.time_ms;
		for (int k = 0; k < 3; ++k)
		{
			r.pos[k]		= s.pos[k];
			r.vel[k]		= s.vel[k];
		}
		r.yaw				= s.yaw;
		r.pitch				= s.pitch;
		r.mstate			= s.mstate;
		r.mstate_wishful	= s.mstate_wishful;
		r.airborne			= s.airborne;
	}
	if (!TASTraceWriteFile(name, m_trace_header, &records.front(), count))
	{
		_snprintf_s			(out_error, sizeof(out_error), _TRUNCATE, "cannot write the trace '%s'", name ? name : "");
		return false;
	}
	Msg						("%s exported trace %s records=%u", c_log_prefix, name, count);
	return true;
}

}

// The engine's hooks, declared by their callers (GamePersistent.cpp, Level.cpp, TasEdDevHost.cpp).
void TasEdSessionAppEnd()
{
	tased::Session().Shutdown();
	tased::JobOnQuit();
	tased::ViewAppEnd();
}

void TasEdSessionLevelDestroy()
{
	tased::Session().OnLevelDestroy();
	tased::JobOnLevelDestroy();
}

// Also true while a start-state job runs (TasEdJobs.h): the autosave is postponed and level changers
// ask nothing then too.
bool TasEdSessionExists()
{
	return tased::SessionActive() || tased::Session().RequestsPending() || tased::JobActive();
}

// autosave_manager.cpp: changes with every session that opens, so that a postponed autosave is logged
// once per session.
u32 TasEdSessionSerial()
{
	return tased::s_open_serial;
}

// level_changer.cpp and UIGameSP.cpp: true when a session or a start-state job exists and took the
// request, which is then not sent (a job fails on it).
bool TasEdSessionLevelChange(LPCSTR changer_name)
{
	if (tased::JobActive())
	{
		tased::JobOnLevelChange(changer_name);
		return true;
	}
	if (!tased::SessionActive())
		return false;
	tased::Session().OnLevelChangeRequested(changer_name);
	return true;
}

// level_changer.cpp: a start-state job runs (it takes every level change touch and fails on it).
bool TasEdSessionJobActive()
{
	return tased::JobActive();
}

// level_changer.cpp: a No answered a level changer while a session or a start-state job exists. A job still
// fails on it; a session logs it and goes on (never EndLive, never AdvOnLevelChange). The changer's id is
// the level's concern (the warp), not the session's.
bool TasEdSessionLevelChangeRejected(LPCSTR changer_name, u16 changer_id)
{
	if (tased::JobActive())
	{
		tased::JobOnLevelChange(changer_name);
		return true;
	}
	if (!tased::SessionActive())
		return false;
	tased::Session().OnLevelChangeRejected(changer_name, changer_id);
	return true;
}

// TasEdView.cpp: the session as the view needs it, with plain types (TasEdView.h).
bool TasEdSessionOpen()
{
	return tased::SessionActive();
}

// Explosive.cpp, CExplosive::ExplodeWaveProcessObject (design 2026-12-09-tas-grenade-stable, A3; TasEdLiveBlast.h): a blast of the
// actor's own explosive on the actor in a live world of an active session goes to the session's record (A1, A2); 0 otherwise.
int TasEdLiveBlastOutcome(u16 item_id, CObject* blasted, u16 initiator, Fvector& centre, float& effect)
{
	if (!tased::SessionActive() || TasEdWorldFrozen() || !g_actor || !blasted || blasted != static_cast<CObject*>(g_actor) || initiator != g_actor->ID())
		return 0;
	return tased::Session().LiveBlastOutcome(item_id, centre, effect);
}

// UIGameSP.cpp: the tick of the loot window mirror's log lines (design 2026-12-01-tas-corpse-use-prediction, 7): the
// run's cursor, the tick a pulse dispatched now names; -1 without a session.
int TasEdSessionRunTick()
{
	return tased::SessionActive() ? (int)tased::Session().RunCursor() : -1;
}

// Level_input.cpp: a fire or zoom hold's mouse button pressed while the loot window mirror is open, which the window
// takes as a click (design 2026-12-01-tas-corpse-use-prediction, 6). right: MOUSE_2.
void TasEdLootHoldClick(bool right)
{
	if (tased::SessionActive())
		tased::Session().OnLootHoldClick(right);
}

// TasEdDevHost.cpp: "tas_editor_dev perturb <tick> [every]".
void TasEdSessionPerturb(u32 tick, bool every)
{
	tased::Session().SetPerturb(tick, every);
}

// TasEdDevHost.cpp, "tas_editor_dev stop_program <tick>".
void TasEdSessionForeignStop(u32 tick)
{
	tased::Session().SetForeignStop(tick);
}

// TasEdDevHost.cpp, "tas_editor_dev save_absent <0|1>": the session's save looks absent to the check of a
// reset by reload, a live run and a close in the level (CSession::SaveForReload).
bool g_tas_ed_dev_save_absent = false;
void TasEdSessionDevSaveAbsent(bool absent)
{
	g_tas_ed_dev_save_absent	= absent;
}
