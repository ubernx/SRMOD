#include "stdafx.h"
#include "../TasFrozenWindows.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdBrowser.h"
#include "TasEdSaves.h"
#include "TasEdProjects.h"
#include "TasEdJobs.h"
#include "TasEdWorld.h"
#include "TasEdPhysics.h"
#include "TasEdInput.h"
#include "TasEdView.h"
#include "core/TasEdScriptText.h"
#include "core/TasEdStartWorld.h"
#include "TasEdStartWorld.h"
#include "../../TASLockstep.h"
#include "../../TASLevelReload.h"
#include "../../TASReplayer.h"
#include "../../SpeedrunTimer.h"
#include "../../Strafebot.h"
#include "../../xr_ioconsole.h"
#include "../../xr_ioc_cmd.h"
#include "../Level.h"
#include "../TasEntryPoses.h"

// Opening a session, its boots and its end (spec 6.2, 7.8, 7.9, amendments F12, R3, W5, K11).

// TasEdRender.h, declared here alone (as in TasEdConsole.cpp): its front-end headers need the grammar
// header on the include path.
namespace tased {
void DemoStop();
bool DemoActive();
}

extern bool g_tas_ed_dev_save_absent;     // TasEdSession.cpp: "tas_editor_dev save_absent 1"
extern BOOL g_tas_grenade_stable;         // console_commands.cpp: tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S1)
// Actor_Network.cpp (design 2026-12-05-tas-editor-entry-credit, S3): the next local actor spawn of an editor session that was
// loaded from save_name, on the level level_name, gets the map-switch stamina credit of a changer arrival. NULL disarms; every
// actor spawn takes the armed name, credited or not.
extern void TASStaminaMapswitchArmEditorBoot(LPCSTR save_name, LPCSTR level_name);

namespace tased {

namespace {
	const char* const	c_log_prefix			= "[tas_editor]";
	const char* const	c_strafebot_names[5]	= { "tas_strafebot", "tas_strafebot_side", "tas_strafebot_kick_margin", "tas_strafebot_band_margin", "tas_strafebot_nofrontback" };

	bool console_status(LPCSTR name, std::string& out)
	{
		out.clear();
		if (!Console)
			return false;
		CConsole::vecCMD_IT it		= Console->Commands.find(name);
		if (it == Console->Commands.end())
			return false;
		IConsole_Command::TStatus	status;
		it->second->Status			(status);
		out							= status;
		return true;
	}
}

// ---------------------------------------------------------------------------------------------
// Opening.

bool CSession::RequestOpen(LPCSTR script_key, string256& out_error)
{
	out_error[0]					= 0;
	const char* key					= script_key ? script_key : "";
	// The demo editor holds the game: no TAS session then (design 2026-12-14-srm-demos, C.3 point 4).
	if (LPCSTR srm_owner = TASEditorOtherOwner())
	{
		_snprintf_s					(out_error, sizeof(out_error), _TRUNCATE, "%s holds the game", srm_owner);
		return false;
	}
	if (m_state != eStateIdle || m_req_open || g_tas_editor_session)
	{
		// The dev host's frame modes also set g_tas_editor_session (F2-M16): said as such.
		strcpy_s					(out_error, sizeof(out_error), JobActive() ? "a start-state job is running"
										: (m_state == eStateIdle && !m_req_open) ? "the development host's frame modes are on (tas_editor_dev off ends them)"
										: "a session is already open");
		return false;
	}
	TASEdRefreshLibrary				();
	const int index					= TASEdFindScript(key);
	STASEdScriptInfo				info;
	if (index < 0 || !TASEdScriptInfo((u32)index, info))
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "script '%s' not found", key);
		return false;
	}
	std::string						text;
	LPCSTR file_name				= strrchr(info.path, '\\');
	file_name						= file_name ? file_name + 1 : info.path;
	const TASProgramId probe		= ProjectReadFile(info.path, text) ? TASEdCompileText(text.data(), (u32)text.size(), file_name) : 0;
	if (!probe)
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "the replayer cannot compile '%s'", key);
		return false;
	}
	TASEdReleaseProgram				(probe);

	std::string						save;
	if (!FindStatsValue(text, "save_name", save) || save.empty())
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "script '%s' has no save_name", key);
		return false;
	}
	if (SaveNameIsRefused(save.c_str()))
	{
		SaveRefusedSentence			(save.c_str(), out_error);
		return false;
	}
	// The editor's own reader checks the file before anything of the engine reads it: a missing or
	// damaged save asserts there. The folder is rescanned, so the engine's index matches the disk.
	SaveRescan						();
	SSaveInfo						save_info;
	if (save.size() >= sizeof(m_info.save_name) || !SaveExists(save.c_str()))
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' not found", save.c_str());
		return false;
	}
	if (!SaveRead(save.c_str(), save_info))
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' cannot be used: %s", save.c_str(), save_info.problem);
		return false;
	}
	if (info.type == tasg::eScriptLevel && tasg::NormalizeLevelKey(save_info.level_name) != std::string(info.level_key))
	{
		_snprintf_s				(out_error, sizeof(out_error), _TRUNCATE, "save '%s' is on level '%s', the script is for '%s'", save.c_str(), save_info.level_name, info.level_name);
		return false;
	}

	ZeroMemory						(&m_info, sizeof(m_info));
	strcpy_s						(m_info.script_key, sizeof(m_info.script_key), info.key);
	strcpy_s						(m_info.script_path, sizeof(m_info.script_path), info.path);
	strcpy_s						(m_info.save_name, sizeof(m_info.save_name), save.c_str());
	strcpy_s						(m_info.level_name, sizeof(m_info.level_name), save_info.level_name);
	m_info.script_type				= info.type;
	m_info.early_start				= g_tas_replayer_level_scripts_early;
	m_info.lockstep					= (g_tas_lockstep >= 1 && g_tas_lockstep <= 4) ? g_tas_lockstep : 1;
	// Read from the user's own values, before the session borrows them: outside the editor the replayer
	// runs a script in lockstep only when tas_lockstep is 1 to 4 or the automatic mode is on.
	m_info.lockstep_outside			= (g_tas_lockstep >= 1 && g_tas_lockstep <= 4) || g_tas_lockstep_auto;
	m_info.lockstep_fixed_outside	= g_tas_lockstep >= 1 && g_tas_lockstep <= 4;
	m_text							= text;
	// H1 (plan 2026-12-05 tas-editor-hardreload-boot): a level_hardreload project whose save is not dead (no space restrictor
	// with an empty logic header, e.g. the level-change autosave) boots through the true run's in-place hard reload. The dead
	// save of a session before is never reused: it is deleted here and written again by this session's first boot.
	m_hr_needed						= false;
	m_hr_phase						= false;
	m_hr_reloaded					= false;
	m_hr_name[0]					= 0;
	m_boot_save[0]					= 0;
	if (info.type == tasg::eScriptLevel && info.reload == tasg::eReloadHard)
	{
		m_hr_needed					= !save_info.objects_read || save_info.dead_restrictors == 0;
		if (save_info.objects_read)
			Msg						("%s hard reload boot: project save %s has %u dead restrictors -> %s", c_log_prefix, m_info.save_name,
										 save_info.dead_restrictors, m_hr_needed ? "reload" : "no reload");
		else
			Msg						("%s hard reload boot: project save %s has unreadable objects (dead restrictors unknown) -> reload", c_log_prefix, m_info.save_name);
		if (m_hr_needed)
		{
			SaveMakeBootName		(m_info.script_key, m_hr_name);
			// SaveDelete also takes a lone picture (one the engine wrote after the 10 s follow of a session before ran out).
			string256				error;
			if (!SaveDelete(m_hr_name, error))
				Msg					("%s hard reload boot: the dead save %s of a session before cannot be deleted: %s", c_log_prefix, m_hr_name, error);
		}
	}
	// S1 (design 2026-12-06-tas-editor-softreload-boot): a level_reload project whose save is a raw level-change autosave (the
	// content rule of the entry credit) boots through the true run's soft reload: armed at the early point, the live save
	// written at the first live save point after it, then loaded. A save that is already a reloaded live state (a job's) or
	// whose objects cannot be read boots as before. The live save of a session before is never reused: it is deleted here.
	m_sr_needed						= false;
	m_sr_phase						= false;
	m_sr_armed						= false;
	m_sr_reloaded					= false;
	m_sr_name[0]					= 0;
	if (info.type == tasg::eScriptLevel && info.reload == tasg::eReloadSoft)
	{
		m_sr_needed					= save_info.objects_read && save_info.level_change_entry;
		if (save_info.objects_read)
			Msg						("%s soft reload boot: project save %s %s a level-change autosave -> %s", c_log_prefix, m_info.save_name,
										 save_info.level_change_entry ? "is" : "is not", m_sr_needed ? "reload" : "no reload");
		else
			Msg						("%s soft reload boot: project save %s has unreadable objects -> no reload", c_log_prefix, m_info.save_name);
		SaveMakeBootName			(m_info.script_key, m_sr_name, c_boot_prefix_soft);
		// SaveDelete also takes a lone picture (one the engine wrote after the 10 s follow of a session before ran out).
		string256					error;
		if (!SaveDelete(m_sr_name, error))
			Msg						("%s soft reload boot: the live save %s of a session before cannot be deleted: %s", c_log_prefix, m_sr_name, error);
	}
	// S2 (design 2026-12-05-tas-editor-entry-credit): a project save that is a raw level-change autosave gets the map-switch
	// stamina credit of a changer arrival at every boot that loads it (StartBoot arms it), whatever the script type. The true
	// run's lockstep is logged next to it: without it the true run gets a partial vanilla regain instead (S6).
	m_credit_entry					= save_info.level_change_entry;
	if (save_info.objects_read)
		Msg							("%s map switch credit: project save %s %s (%s, binder level %s) -> %s; save level %s, true run lockstep %s", c_log_prefix,
									 m_info.save_name, m_credit_entry ? "is a level-change autosave" : "is not a level-change autosave",
									 save_info.entry_changer[0] ? save_info.entry_changer : "no changer destination", save_info.binder_level[0] ? save_info.binder_level : "unread",
									 m_credit_entry ? "credit" : "no credit", save_info.level_name, m_info.lockstep_outside ? "on" : "off");
	else
		Msg							("%s map switch credit: project save %s has unreadable objects -> no credit", c_log_prefix, m_info.save_name);
	TASStaminaMapswitchArmEditorBoot	(NULL, NULL);

	CkSessionReset					();     // nothing of the checkpoints of a session before (TasEdCheckpoints.cpp)
	m_start_capture.valid			= false;   // W1: the boot of this open captures its own start world
	m_start_capture.objects.clear	();
	m_start_used.clear				();
	m_logged_warnings.clear			();     // the project opens: each compile warning is logged once again
	ApplyTextTokens					(text);
	m_path.Clear					();
	ClearEndNotes					();
	m_bot_jumps.clear				();
	ClearThrows						();
	m_live_changer_tick				= u32(-1);
	m_live_reject_tick				= u32(-1);
	m_live_reject_stays				= false;
	++m_path_revision;
	m_live.Clear					();
	ClearLiveThrows					();
	m_live_valid					= false;
	m_open_start[0]					= save_info.position.x; m_open_start[1] = save_info.position.y; m_open_start[2] = save_info.position.z;
	FindAlsoAutostarts				();
	m_cursor						= 0;
	m_limit							= u32(-1);
	m_known_horizon					= 0;			// the model gives the stored path's (ModelOnOpen)
	// Nothing of a session before answers for this one until its first takeover (C-M1, C-M2 of the
	// whole-branch review): the playhead, the status, the finish, the re-run difference and the run's flags.
	m_text_refused					= false;
	m_playhead						= 0;
	m_finish_index					= -1;
	m_rerun_differs					= u32(-1);
	m_armed							= false;
	m_after_difference				= false;
	ZeroMemory						(&m_status, sizeof(m_status));
	m_status.status					= eStatusSimulating;
	m_status.unvouched_from			= u32(-1);
	m_status.verify_tick			= u32(-1);
	// S12 (design 2026-12-09-tas-grenade-stable): the value of tas_grenade_stable the session starts with; the first boot's
	// ResetRun notes it again for the path it records.
	m_env_grenade_stable			= g_tas_grenade_stable ? TRUE : FALSE;
	m_env_refused					= -1;

	// The session is the frame loop's host from the next frame on; PlanFrame applies the open.
	m_req_open						= true;
	TASEditorSetHost				(this);
	g_tas_editor_session			= TRUE;
	Changed							();
	// A demo of "tas_editor_ui demo" left on would hide the session's lists until "demo off" (G2-M21 of
	// the whole-branch review): the open ends it.
	if (DemoActive())
	{
		DemoStop					();
		Msg							("%s demo off: a session opened", c_log_prefix);
	}
	Msg								("%s open %s save=%s level=%s", c_log_prefix, m_info.script_key, m_info.save_name, m_info.level_name);
	ModelOnOpen						();
	return true;
}

void CSession::RequestClose(bool stay_in_level, int to)
{
	if (m_state == eStateIdle && !m_req_open)
		return;
	m_req_close						= true;
	m_req_close_stay				= stay_in_level;
	m_req_close_to					= to;
}

// ---------------------------------------------------------------------------------------------
// What a session borrows (spec 7.9, K11).

void BorrowGame(ITASEdObserver* observer, ITASEditorHost* host, int lockstep, SBorrowedGame& out_saved)
{
	// A program of the user's that runs now ends here, as it would with any load.
	if (TASReplayerIsRunning())
		TASReplayerStop				();
	out_saved.replayer				= g_tas_replayer;
	out_saved.lockstep				= g_tas_lockstep;
	out_saved.block_input			= g_tas_block_real_input;
	g_tas_replayer					= TRUE;
	g_tas_lockstep					= (lockstep >= 1 && lockstep <= 4) ? lockstep : 1;
	g_tas_block_real_input			= TRUE;
	SpeedrunTimerSetSuspended		(TRUE);
	TASEdSetSessionActive			(TRUE);
	TASEdSetObserver				(observer);
	TASEditorSetHost				(host);
	g_tas_editor_session			= TRUE;
}

void GiveBackGame(const SBorrowedGame* saved)
{
	TASStaminaMapswitchArmEditorBoot	(NULL, NULL);     // no editor boot's credit outlives the session (design 2026-12-05-tas-editor-entry-credit, S3)
	TASEdSetObserver				(NULL);
	TASEdSetSessionActive			(FALSE);
	if (saved)
	{
		g_tas_replayer				= saved->replayer;
		g_tas_lockstep				= saved->lockstep;
		g_tas_block_real_input		= saved->block_input;
	}
	SpeedrunTimerSetSuspended		(FALSE);
	g_tas_editor_session			= FALSE;
	TASEditorSetHost				(NULL);
}

void LoadGameSave(LPCSTR save_name, bool new_game)
{
	if (!g_pGameLevel)
	{
		string512					command;
		_snprintf_s					(command, sizeof(command), _TRUNCATE, "start server(%s/single/alife/%s) client(localhost)", save_name, new_game ? "new" : "load");
		Console->Execute			("main_menu off");
		Console->Execute			(command);
		return;
	}
	string512						server;
	_snprintf_s						(server, sizeof(server), _TRUNCATE, new_game ? "%s/single/alife/new" : "%s/single/alife", save_name);
	Engine.Event.Defer				("KERNEL:disconnect");
	Engine.Event.Defer				("KERNEL:start", size_t(xr_strdup(server)), size_t(xr_strdup("localhost")));
}

void CSession::Borrow()
{
	// A running program puts back the values it found at its start when it stops (spec A7): it is
	// stopped before the session notes the strafebot's values, so they are the user's.
	if (TASReplayerIsRunning())
		TASReplayerStop				();
	// The names here and the borrowed array in TasEdSession.h must stay the same size.
	C_ASSERT					(sizeof(c_strafebot_names) / sizeof(c_strafebot_names[0]) == sizeof(m_borrowed.strafebot) / sizeof(m_borrowed.strafebot[0]));
	for (int i = 0; i < (int)(sizeof(c_strafebot_names) / sizeof(c_strafebot_names[0])); ++i)
		console_status				(c_strafebot_names[i], m_borrowed.strafebot[i]);
	BorrowGame						(this, this, m_info.lockstep, m_borrowed.game);
	m_borrowed_valid				= true;
	InputAttach						();
}

// The strafebot's console values as they were at the session's start: every boot starts from them.
void CSession::ApplyStrafebotValues()
{
	if (!m_borrowed_valid || !Console)
		return;
	for (int i = 0; i < (int)(sizeof(c_strafebot_names) / sizeof(c_strafebot_names[0])); ++i)
	{
		std::string					current;
		if (m_borrowed.strafebot[i].empty() || !console_status(c_strafebot_names[i], current) || current == m_borrowed.strafebot[i])
			continue;
		string256					command;
		_snprintf_s					(command, sizeof(command), _TRUNCATE, "%s %s", c_strafebot_names[i], m_borrowed.strafebot[i].c_str());
		Console->Execute			(command);
	}
}

void CSession::GiveBack()
{
	InputDetach						();
	GiveBackGame					(m_borrowed_valid ? &m_borrowed.game : NULL);
	// The strafebot's values follow the replayer's, lockstep's and real input's, as before the shared
	// part moved to GiveBackGame (a job borrows no strafebot values).
	ApplyStrafebotValues			();
	m_borrowed_valid				= false;
	g_tas_editor_quiet_load			= FALSE;
	// A frozen session ended the visuals of a precache it took over (TASEditorEndPrecacheVisuals). Given
	// back without a load (a close to the browser, a compile failure at a takeover) while that precache
	// still counts, the rest of its countdown would draw the loading picture without its shaders, a black
	// and silent frame each: the countdown ends here.
	if (g_tas_editor_owns_frame && Device.dwPrecacheFrame)
		TASEditorEndPrecache		();
	g_tas_editor_owns_frame			= FALSE;
}

// ---------------------------------------------------------------------------------------------
// Boots.

// A reset by reload, a live run and a close in the level load the save again. The save is checked
// when the session opens; one removed since then ends in a refusal with a toast here, not in the
// engine's fatal error of a load without its file. A run under way stops, and the prediction is
// stale: nothing can be simulated again.
// The boot's save (H3 of plan 2026-12-05 tas-editor-hardreload-boot) is the dead save once it is written, else the project's
// (whose boot writes the dead save again); a close in the level (original) loads the project's own save.
bool CSession::SaveForReload(bool original)
{
	if (!g_tas_ed_dev_save_absent && (SaveExists(m_info.save_name) || (!original && m_boot_save[0] && SaveExists(m_boot_save))))
		return true;
	Msg								("%s refused: the save '%s' does not exist any more, the session cannot load it", c_log_prefix, m_info.save_name);
	FlushLog						();
	string256						text;
	sprintf_s						(text, sizeof(text), "The save '%s' does not exist any more", m_info.save_name);
	CkToast							(text, 3);
	if (m_state == eStateFirstRun || m_state == eStateSimulating || m_state == eStatePlaying)
		StopRun						();
	// The end of a live run returns to Edit by reload: without the save the live world cannot be frozen
	// again, so the session closes to the main menu (it never hands a running world to the player).
	if (m_state == eStateLive)
		RequestClose				(false);
	m_status.status					= eStatusStale;
	sprintf_s						(m_status.reason, sizeof(m_status.reason), "the save '%s' does not exist any more", m_info.save_name);
	Changed							();
	return false;
}

// Loads the attached save the way the engine would: from the main menu with "start", on the save's
// own level with the same-level shortcut Game:QuickLoad, on another level with disconnect and start,
// as the engine's load handler does (research map 07, sections 2.2 to 2.5).
void CSession::StartBoot(bool stay)
{
	ReleaseProgramPause				();
	CkOnBoot						();
	// The strafebot's one summary slot holds nothing of a run before this boot (a jump of the user's game
	// at the session's start, the last jump of the run the boot replaces).
	SStrafebotJumpSummary			summary;
	while (StrafebotTakeJumpSummary(summary))
		;
	ApplyStrafebotValues			();
	m_boot_title_seen				= false;
	m_boot_stay						= stay;
	m_boot_level_change				= false;
	m_state							= stay ? eStateClosing : eStateBooting;
	Changed							();
	// H2, H3 (plan 2026-12-05 tas-editor-hardreload-boot): a level_hardreload project whose save is not dead boots from its
	// dead save once that is written; until then (or when it is gone) the boot loads the project save and writes it at the
	// early autostart point (HardReloadBoot). A close in the level loads the project's own save: the world handed back is
	// the one the user opened.
	LPCSTR save						= m_info.save_name;
	m_hr_phase						= false;
	m_hr_reloaded					= false;
	if (!stay && m_hr_needed)
	{
		if (m_boot_save[0] && SaveExists(m_boot_save))
			save					= m_boot_save;
		else
		{
			if (m_boot_save[0])
				Msg					("%s hard reload boot: the dead save %s does not exist any more, this boot writes it again", c_log_prefix, m_boot_save);
			m_boot_save[0]			= 0;
			m_hr_phase				= true;
		}
	}
	// S2, S5 (design 2026-12-06-tas-editor-softreload-boot): the same for a level_reload project on a raw level-change
	// autosave: its live save once written, else the project save, whose early autostart point arms the soft reload.
	m_sr_phase						= false;
	m_sr_armed						= false;
	m_sr_reloaded					= false;
	if (!stay && m_sr_needed)
	{
		if (m_boot_save[0] && SaveExists(m_boot_save))
			save					= m_boot_save;
		else
		{
			if (m_boot_save[0])
				Msg					("%s soft reload boot: the live save %s does not exist any more, this boot writes it again", c_log_prefix, m_boot_save);
			m_boot_save[0]			= 0;
			m_sr_phase				= true;
		}
	}
	// S3 (design 2026-12-05-tas-editor-entry-credit): a boot that loads the project save, a raw level-change autosave, gets the
	// map-switch credit at its actor's spawn; a boot of the dead save (which holds the credit already) and a close in the level
	// (the user's world, as a menu load of that save) get none.
	if (!stay && m_credit_entry && save == m_info.save_name)
		TASStaminaMapswitchArmEditorBoot	(m_info.save_name, m_info.level_name);
	else
		TASStaminaMapswitchArmEditorBoot	(NULL, NULL);
	if (g_pGameLevel && tasg::NormalizeLevelKey(*Level().name()) == tasg::NormalizeLevelKey(m_info.level_name) && !CkForceLevelBoot())
	{
		g_tas_editor_quiet_load		= TRUE;
		Engine.Event.Defer			("Game:QuickLoad", size_t(xr_strdup(save)), 0);
		return;
	}
	m_boot_level_change				= g_pGameLevel != NULL;
	LoadGameSave					(save, false);
}

namespace {
	// HardReloadBoot's (or SoftReloadSave's) own "save" is under way: the console's save guard (TasEdConsole.cpp) lets this one save through
	// while the session is open, as it does a start-state job's (JobSaving). Raised around that one Console call only.
	bool					s_hr_saving				= false;
	// The engine's record of the last save written (TASLevelReload.h) before the session's first dead save, and the
	// record's serial of the session's last dead save: HardReloadDrop puts the record back while no other save followed,
	// so that a session leaves the entry certificate of a level_hardreload or level_reload true run as it found it.
	tasreload::SSaveRecord	s_hr_track_before;
	bool					s_hr_track_kept			= false;
	unsigned				s_hr_track_serial		= 0;
}

bool SessionSaving()
{
	return s_hr_saving;
}

// The autostart point of a boot in m_hr_phase (H2 of plan 2026-12-05 tas-editor-hardreload-boot; the early timing unless a
// live scheduler pass came first, AutostartPointTiming): the true run's in-place hard reload (TASReplayer.cpp
// IssueHardReloadInPlace) with a private save, before anything of the session touches the loaded world (no start world
// capture, no takeover, no freeze). TRUE: a load is issued and nothing more happens at this point: the dead save's, whose
// autostart point takes the start over from the dead world, or (HardReloadFails) the project save's again. FALSE: this boot
// goes on without the reload at this point (after a live pass: every later boot of the session too).
bool CSession::HardReloadBoot()
{
	m_hr_phase						= false;
	if (g_tas_live_pass)
	{
		// A live scheduler pass ran before this point: a save now would be a live one (the job's guard, TasEdJobs.cpp). The
		// decision is then at the usual point (AutostartPointTiming): the takeover is today's. The session keeps one world:
		// the path, checkpoint 0 and the start keys now come from the live one, so no later boot tries the reload again.
		m_hr_needed					= false;
		m_boot_save[0]				= 0;
		Msg							("%s hard reload boot: a live scheduler pass ran before the dead save, this and every later boot of the session go on without the reload (precache %u)", c_log_prefix, Device.dwPrecacheFrame);
		FlushLog					();
		return false;
	}
	tasreload::SSaveRecord			before;
	TASSaveTrackLast				(before);
	const bool poses				= g_tas_hardreload_entry_poses && tas_entry_poses::HasRecords();
	string256						command;
	_snprintf_s						(command, sizeof(command), _TRUNCATE, "save %s", m_hr_name);
	SaveForget						(m_hr_name);
	// Plan 2026-12-05 (level_hardreload keeps the entry save's poses, 3.3): this one save writes the load's poses, as the
	// true run's quicksave does; the save is synchronous and lowers the flag itself.
	g_tas_save_entry_poses			= g_tas_hardreload_entry_poses;
	s_hr_saving						= true;
	Console->Execute				(command);
	s_hr_saving						= false;
	g_tas_save_entry_poses			= FALSE;
	tasreload::SSaveRecord			after;
	TASSaveTrackLast				(after);
	SaveRescan						();
	// The record moved with any written save, even one whose file is gone at once: the session's end puts it back.
	if (after.serial != before.serial)
	{
		if (!s_hr_track_kept)
		{
			s_hr_track_before		= before;
			s_hr_track_kept			= true;
		}
		s_hr_track_serial			= after.serial;
	}
	if (after.serial == before.serial || !SaveExists(m_hr_name))
		return HardReloadFails		("was not written");
	// A project save's fixed old file time (P11): the main menu's "last save" (the newest .sav) never takes the private save.
	if (!SaveMakePrivate(m_hr_name))
		Msg							("%s hard reload boot: the file time of the dead save %s cannot be set", c_log_prefix, m_hr_name);
	SSaveInfo						written;
	SaveRead						(m_hr_name, written);
	if (written.objects_read && written.dead_restrictors == 0)
	{
		// A save that came out live (the restrictors' logic was up already) is no dead save: it goes, and no boot uses it.
		string256					error;
		if (!SaveDelete(m_hr_name, error))
			Msg						("%s hard reload boot: the save %s cannot be deleted: %s", c_log_prefix, m_hr_name, error);
		return HardReloadFails		("came out live (0 dead restrictors)");
	}
	Msg								("%s hard reload boot: dead save %s written (entry poses %s, %u objects, %u dead restrictors) at precache %u", c_log_prefix, m_hr_name,
									 poses ? "kept" : "not kept", written.object_count, written.dead_restrictors, Device.dwPrecacheFrame);
	FlushLog						();
	strcpy_s						(m_boot_save, sizeof(m_boot_save), m_hr_name);
	m_hr_reloaded					= true;
	g_tas_editor_quiet_load			= TRUE;
	// The dead save holds the credit of this boot's spawn (design 2026-12-05-tas-editor-entry-credit, S5): its load gets none.
	TASStaminaMapswitchArmEditorBoot	(NULL, NULL);
	Engine.Event.Defer				("Game:QuickLoad", size_t(xr_strdup(m_boot_save)), 0);
	return true;
}

// The dead save of HardReloadBoot was not written or came out live: no boot of this session tries the reload again (a
// failure here repeats). The takeover stays at the point a boot without the reload has: with the session's early start
// that is this early point (FALSE: the takeover follows here); without it the project save is loaded again (TRUE), and the
// takeover follows at the usual point of that load, as in every later boot.
bool CSession::HardReloadFails(LPCSTR what)
{
	m_hr_needed						= false;
	m_boot_save[0]					= 0;
	Msg								("%s hard reload boot: the dead save %s %s, this and every later boot of the session go on without the reload%s", c_log_prefix,
									 m_hr_name, what, m_info.early_start ? "" : "; the project save is loaded again");
	FlushLog						();
	if (m_info.early_start)
		return false;
	g_tas_editor_quiet_load			= TRUE;
	// The project save again: as every boot that loads it, a raw level-change autosave gets the credit (design
	// 2026-12-05-tas-editor-entry-credit, S3); the spawn of the load before took its arming.
	if (m_credit_entry)
		TASStaminaMapswitchArmEditorBoot	(m_info.save_name, m_info.level_name);
	else
		TASStaminaMapswitchArmEditorBoot	(NULL, NULL);
	Engine.Event.Defer				("Game:QuickLoad", size_t(xr_strdup(m_info.save_name)), 0);
	return true;
}

// Shutdown (H4 of plan 2026-12-05 tas-editor-hardreload-boot): the private dead save goes with its session. While its load is
// issued and not yet reached it stays (the load would find no file); the next open of the script deletes it. The engine's
// last-save record is put back as the session found it while no other save followed the session's dead save (or the live save
// of a level_reload session, design 2026-12-06-tas-editor-softreload-boot, S3: its line says soft).
void CSession::HardReloadDrop()
{
	if (s_hr_track_kept)
	{
		tasreload::SSaveRecord		now;
		TASSaveTrackLast			(now);
		if (now.serial == s_hr_track_serial)
		{
			TASSaveTrackRestore		(s_hr_track_before);
			Msg						("%s %s reload boot: the engine's last-save record is %s again", c_log_prefix, m_sr_name[0] ? "soft" : "hard",
										 s_hr_track_before.name[0] ? s_hr_track_before.name : "none");
		}
		s_hr_track_kept				= false;
	}
	if (!m_hr_name[0])
		return;
	if (m_hr_reloaded)
		Msg							("%s hard reload boot: the dead save %s stays, its load is under way", c_log_prefix, m_hr_name);
	else if (SaveExists(m_hr_name))
	{
		string256					error;
		if (SaveDelete(m_hr_name, error))
			Msg						("%s hard reload boot: the dead save %s was deleted", c_log_prefix, m_hr_name);
		else
			Msg						("%s hard reload boot: the dead save %s cannot be deleted: %s", c_log_prefix, m_hr_name, error);
	}
	else
	{
		// No .sav: a lone picture of it (written after its follow ran out) goes too.
		string256					error;
		SaveDelete					(m_hr_name, error);
	}
	m_hr_name[0]					= 0;
	m_boot_save[0]					= 0;
	m_hr_needed						= false;
	m_hr_phase						= false;
	m_hr_reloaded					= false;
}

namespace {
	// S4 (design 2026-12-06-tas-editor-softreload-boot): an armed soft reload boot waits at most this long for its live save
	// point (a pass that runs unpaused with the actor comes within a frame or a few; a boot never hangs).
	const float				c_sr_wait_limit_s		= 60.f;
}

// The live save point (TASReplayerEditor.h, called after every scheduler pass that ran unpaused with an actor): an armed soft
// reload boot writes its live save here, where the true run's armed level_reload start writes its quicksave (TASReplayer.cpp
// LiveSavePoint, before the replayer's own armed reload, which an editor session never has). Nothing happens unless armed.
void CSession::OnLiveSavePoint()
{
	if (!m_sr_armed)
		return;
	m_sr_armed						= false;
	SoftReloadSave					();
}

// S3 (design 2026-12-06-tas-editor-softreload-boot): the true run's soft reload (TASReplayer.cpp IssueSoftReload) with a private
// save: the console's "save" under the session's guard, the poses of this tick (no entry poses), then the load of that save;
// its autostart point takes the game over. A save that was not written fails the soft boot for the session (SoftReloadFails).
void CSession::SoftReloadSave()
{
	tasreload::SSaveRecord			before;
	TASSaveTrackLast				(before);
	string256						command;
	_snprintf_s						(command, sizeof(command), _TRUNCATE, "save %s", m_sr_name);
	SaveForget						(m_sr_name);
	// The true run's soft quicksave keeps the poses of its tick: tas_hardreload_entry_poses is for level_hardreload only.
	g_tas_save_entry_poses			= FALSE;
	s_hr_saving						= true;
	Console->Execute				(command);
	s_hr_saving						= false;
	g_tas_save_entry_poses			= FALSE;
	tasreload::SSaveRecord			after;
	TASSaveTrackLast				(after);
	SaveRescan						();
	// The record moved with any written save, even one whose file is gone at once: the session's end puts it back.
	if (after.serial != before.serial)
	{
		if (!s_hr_track_kept)
		{
			s_hr_track_before		= before;
			s_hr_track_kept			= true;
		}
		s_hr_track_serial			= after.serial;
	}
	if (after.serial == before.serial || !SaveExists(m_sr_name))
	{
		SoftReloadFails				("was not written");
		return;
	}
	// A project save's fixed old file time (P11): the main menu's "last save" (the newest .sav) never takes the private save.
	if (!SaveMakePrivate(m_sr_name))
		Msg							("%s soft reload boot: the file time of the live save %s cannot be set", c_log_prefix, m_sr_name);
	SSaveInfo						written;
	SaveRead						(m_sr_name, written);
	Msg								("%s soft reload boot: live save %s written (%u objects) at tick %I64u precache %u", c_log_prefix, m_sr_name,
									 written.object_count, g_tas_tick, Device.dwPrecacheFrame);
	FlushLog						();
	strcpy_s						(m_boot_save, sizeof(m_boot_save), m_sr_name);
	m_sr_reloaded					= true;
	g_tas_editor_quiet_load			= TRUE;
	// The live save holds the credit of this boot's spawn (S6), as the true run's quicksave holds the arrival's: its load gets none.
	TASStaminaMapswitchArmEditorBoot	(NULL, NULL);
	Engine.Event.Defer				("Game:QuickLoad", size_t(xr_strdup(m_boot_save)), 0);
}

// S4: the live save was not written or did not come in time. No boot of this session tries the soft reload again (a failure
// here repeats). The autostart point of this load is gone (it armed), so the project save is loaded again: its autostart point
// takes the game over on today's raw world at today's point, the credit armed as for every load of it.
void CSession::SoftReloadFails(LPCSTR what)
{
	m_sr_needed						= false;
	m_sr_phase						= false;
	m_sr_armed						= false;
	m_sr_reloaded					= false;
	m_boot_save[0]					= 0;
	Msg								("%s soft reload boot: the live save %s %s, this and every later boot of the session go on without the reload; the project save is loaded again",
									 c_log_prefix, m_sr_name, what);
	FlushLog						();
	g_tas_editor_quiet_load			= TRUE;
	if (m_credit_entry)
		TASStaminaMapswitchArmEditorBoot	(m_info.save_name, m_info.level_name);
	else
		TASStaminaMapswitchArmEditorBoot	(NULL, NULL);
	Engine.Event.Defer				("Game:QuickLoad", size_t(xr_strdup(m_info.save_name)), 0);
}

// S4: the bound of an armed soft reload boot's wait for its live save point (every frame, PlanFrameBody).
void CSession::SoftReloadWait()
{
	if (!m_sr_armed)
		return;
	if (m_state == eStateIdle)
	{
		m_sr_armed					= false;
		return;
	}
	// Only unpaused time counts: a pause (a lost focus, the main menu, the console) holds the live pass back, and the wait
	// starts again after it, so a pause never turns the boot to the raw world.
	if (Device.Paused())
	{
		m_sr_clock.Start			();
		return;
	}
	if (m_sr_clock.GetElapsed_sec() <= c_sr_wait_limit_s)
		return;
	string64						what;
	_snprintf_s						(what, sizeof(what), _TRUNCATE, "did not come within %.0f s", c_sr_wait_limit_s);
	SoftReloadFails					(what);
}

// Shutdown (S7, as H4): the private live save goes with its session; while its load is issued and not yet reached it stays, and
// the next open of the script deletes it. The last-save record is put back by HardReloadDrop, which runs first.
void CSession::SoftReloadDrop()
{
	if (!m_sr_name[0])
		return;
	if (m_sr_reloaded)
		Msg							("%s soft reload boot: the live save %s stays, its load is under way", c_log_prefix, m_sr_name);
	else if (SaveExists(m_sr_name))
	{
		string256					error;
		if (SaveDelete(m_sr_name, error))
			Msg						("%s soft reload boot: the live save %s was deleted", c_log_prefix, m_sr_name);
		else
			Msg						("%s soft reload boot: the live save %s cannot be deleted: %s", c_log_prefix, m_sr_name, error);
	}
	else
	{
		// No .sav: a lone picture of it (written after its follow ran out) goes too.
		string256					error;
		SaveDelete					(m_sr_name, error);
	}
	m_sr_name[0]					= 0;
	m_boot_save[0]					= 0;
	m_sr_needed						= false;
	m_sr_phase						= false;
	m_sr_armed						= false;
	m_sr_reloaded					= false;
}

// The timing of the replayer's decision point (TASReplayerEditor.h): the early point while a boot writes the dead save, as the
// true run's in-place hard reload decides there (H2 of plan 2026-12-05 tas-editor-hardreload-boot).
// Once a live scheduler pass ran, no dead save can come of this load: the decision falls to the usual point (HardReloadBoot
// then goes on without the reload, with today's takeover).
// A boot that arms the soft reload (m_sr_phase, design 2026-12-06-tas-editor-softreload-boot, S2) decides at the early point
// too, live pass or not, as the true run's reload-type decision does (TASReplayer.cpp ReloadDueHere).
int CSession::AutostartPointTiming()
{
	if (m_sr_phase && !m_sr_armed)
		return TASED_TIMING_EARLY;
	return (m_hr_phase && !g_tas_live_pass) ? TASED_TIMING_EARLY : TASED_TIMING_USUAL;
}

// The autostart point of a boot (spec R3): the session starts its own program here, the world frozen.
TASProgramId CSession::OnAutostartPoint(BOOL)
{
	if (m_state == eStateClosing)
	{
		// "tas_editor_close stay": the save is loaded, nothing starts, the live world is the user's.
		Msg							("%s session closed in the level", c_log_prefix);
		FlushLog					();
		Shutdown					();
		return TAS_PROGRAM_NOTHING;
	}
	// S2 (design 2026-12-06-tas-editor-softreload-boot): the soft reload is armed here, as the true run's DecideReload arms it, and
	// nothing of the session touches the loaded world (no capture, no input, no takeover, no freeze, no frame ownership): the
	// frames up to the live save point (OnLiveSavePoint) stay the boot's Pass frames. The live save's load then takes over.
	if (m_sr_phase)
	{
		m_sr_phase					= false;
		m_sr_armed					= true;
		m_sr_clock.Start			();
		Msg							("%s soft reload boot: armed at the early point, precache %u; the save follows the first live scheduler pass", c_log_prefix, Device.dwPrecacheFrame);
		FlushLog					();
		return TAS_PROGRAM_NOTHING;
	}
	// H2 (plan 2026-12-05 tas-editor-hardreload-boot): the dead save first; the next load's autostart point takes over.
	if (m_hr_phase && HardReloadBoot())
		return TAS_PROGRAM_NOTHING;
	if (m_hr_reloaded)
	{
		m_hr_reloaded				= false;
		Msg							("%s hard reload boot: %s reloaded, the takeover follows", c_log_prefix, m_boot_save);
		FlushLog					();
	}
	if (m_sr_reloaded)
	{
		m_sr_reloaded				= false;
		Msg							("%s soft reload boot: %s reloaded, the takeover follows", c_log_prefix, m_boot_save);
		FlushLog					();
	}
	// W1 (plan 2026-12-03-tas-loot-live-vs-true): the start world of a prediction boot, before anything of the session
	// touches the loaded world (the freeze's binder updates and joins, the frozen exo set); every reboot captures again.
	if (m_state == eStateBooting)
		CaptureStartWorld			();
	InputAttach						();     // the editor's receiver on top again after the load: level, editor, console
	ViewBootEnd						();     // the level's objects are spawned: the changer list is made again (TasEdView.h)
	if (m_state == eStateLiveBoot)
		return TakeOverLive			();
	if (m_state != eStateBooting)
		return 0;
	if (m_rerun)
		return TakeOver				();
	g_tas_editor_quiet_load			= FALSE;
	// The frozen run owns the frame from here on; a precache that still counts (the early start) keeps
	// only its counter (TASEditorHost.h).
	g_tas_editor_owns_frame			= TRUE;
	if (Device.dwPrecacheFrame)
		TASEditorEndPrecacheVisuals	();
	if (!PrepareProgram(false))
	{
		Msg							("%s error: the replayer cannot compile '%s'", c_log_prefix, m_info.script_key);
		FlushLog					();
		Shutdown					();
		return TAS_PROGRAM_NOTHING;
	}
	TASTraceSnapshotHeader			(m_trace_header);
	ResetRun						();
	++m_run_serial;					// a new run for the live blasts (design 2026-12-09-tas-grenade-stable, A2), as TakeOver counts one
	// The program was compiled from Text() just now: a text applied during this boot (an edit or a
	// recovery while the level loaded) is the one that runs, and the path is recorded for it.
	m_text_changed					= false;
	STasEdTickWorld					stale;
	TasEdWorldTakeTick				(stale);
	ClearItemNotes					();
	TasEdWorldResetUsedGrenades		();     // the frozen world of the boot has used none of its grenades (design 2026-11-27-tas-fire-zoom-prediction, 3.3)
	// The path's origin for the frozen shot and zoom seeds: the clock of this boot at its takeover, the point every
	// boot of the session reaches with the same path behind it (TakeOver and TakeOverLive set it at the same point).
	TasEdWorldSetSeedOrigin			();
	// The physics glue of the frozen world starts from this world (design 2026-11-27-tas-physics-prediction, 4.1, 4.2,
	// 4.5): emptied, the freeze-time collide keys, the binders' first updates and the door table, the awake joinable
	// shells joined; while the world is still live.
	TasEdPhysFreezeBegin			(true);		// a prediction start (design 2026-12-11-tas-cnpp-pipe-climb, A3)
	TasEdWorldSetFrozen				(true);
	m_state							= eStateFirstRun;
	Changed							();
	CkStartPoint					();
	return m_program;
}

// The start world of this boot (plan 2026-12-03-tas-loot-live-vs-true, W1): every online object with a server entity, its
// P and S, the actor and start_env. start_env holds the user's values of what the session borrows (the strafebot's five,
// tas_lockstep), which are the true run's, not the session's own.
void CSession::CaptureStartWorld()
{
	CTimer							timer;
	timer.Start						();
	TasStartWorldCapture			(m_start_capture.objects);
	const char* const				none = 0;
	TasStartWorldRead				(&none, 0, 0, m_start_capture.actor, 0, 0);
	std::vector<std::pair<std::string, std::string> >	values;
	TasStartWorldEnvValues			(values);
	for (size_t i = 0; i < values.size(); ++i)
	{
		for (int k = 0; k < (int)(sizeof(c_strafebot_names) / sizeof(c_strafebot_names[0])); ++k)
			if (m_borrowed_valid && values[i].first == c_strafebot_names[k] && !m_borrowed.strafebot[k].empty())
				values[i].second	= m_borrowed.strafebot[k];
		if (m_borrowed_valid && values[i].first == "tas_lockstep")
		{
			string16				text;
			sprintf_s				(text, sizeof(text), "%d", m_borrowed.game.lockstep);
			values[i].second		= text;
		}
	}
	m_start_capture.env				= FormatStartEnv(values);
	m_start_capture.valid			= g_pGameLevel != NULL;
	u32 poses						= 0, shells = 0, runtime = 0, duplicates = 0;
	for (size_t i = 0; i < m_start_capture.objects.size(); ++i)
	{
		const STASStartObject& o	= m_start_capture.objects[i];
		poses						+= o.has_pose ? 1 : 0;
		shells						+= o.has_shell ? 1 : 0;
		runtime						+= o.runtime ? 1 : 0;
		duplicates					+= o.duplicate ? 1 : 0;
	}
	SStartActor						actor;
	actor.weight					= m_start_capture.actor.weight;
	actor.items						= m_start_capture.actor.items;
	actor.inv_hash					= m_start_capture.actor.inv_hash;
	actor.power						= m_start_capture.actor.power;
	Msg								("%s start world captured: objects=%u poses=%u shells=%u runtime=%u duplicates=%u actor=%s ms=%u", c_log_prefix,
									 (u32)m_start_capture.objects.size(), poses, shells, runtime, duplicates,
									 m_start_capture.actor.valid ? FormatStartActor(actor).c_str() : "-", timer.GetElapsed_ms());
	Msg								("%s start env: %s", c_log_prefix, m_start_capture.env.c_str());
	FlushLog						();
}

void CSession::NoteStartUsed(u16 id)
{
	CObject* object					= g_pGameLevel ? Level().Objects.net_Find(id) : 0;
	if (!object || !*object->cName())
		return;
	const std::string name			= *object->cName();
	for (size_t i = 0; i < m_start_used.size(); ++i)
		if (m_start_used[i] == name)
			return;
	m_start_used.push_back			(name);
}

// ---------------------------------------------------------------------------------------------
// The end of a session.

void CSession::ApplyClose()
{
	StopProgram						();
	if (m_req_close_stay && g_pGameLevel && SaveForReload(true))
	{
		StartBoot					(true);
		return;
	}
	// A session opened from the project browser returns to it, and so does one closed to the browser
	// (the menu's "Save and exit to browser", "Exit without saving"): its level stays loaded, and the
	// main menu the browser lives in stops it (TasEdBrowser.h). "Main menu" ends in the main menu,
	// whatever opened the session.
	const int to					= m_req_close_to;
	m_req_close_to					= 0;
	const bool opened_by_browser	= BrowserTakesClose(m_info.script_key);
	if (to == 2 && opened_by_browser)
		BrowserAdoptSession			(NULL);
	else if (to == 1 && !opened_by_browser && g_pGameLevel)
		BrowserAdoptSession			(m_info.script_key);
	if ((to == 0 && opened_by_browser) || (to == 1 && g_pGameLevel))
	{
		BrowserHoldForReturn		();     // the srm demo owner stays held until the browser is back (design 2026-12-14-srm-demos, C.3)
		Shutdown					();
		Msg							("%s session closed to the browser", c_log_prefix);
		BrowserReturnFromSession	();
		return;
	}
	if (to == 1)
		BrowserHoldForReturn		();
	Shutdown						();
	if (to == 1)
	{
		Msg							("%s session closed to the browser", c_log_prefix);
		BrowserOpen					();
		return;
	}
	Console->Execute				("disconnect");
}

// "quit" or "disconnect" typed while a session exists: the program stops and everything is given
// back now, while the level still exists, not when the level is destroyed.
void CSession::OnQuitRequested()
{
	Shutdown						();
}

// A load the editor did not start ("load" typed in the console): the session ends first, so that the
// world is live and the load arrives as it would outside the editor.
void CSession::OnForeignLoad()
{
	if (m_state == eStateIdle && !m_req_open)
		return;
	EndSession						("session ended: the level was unloaded");
}

void CSession::EndSession(LPCSTR message)
{
	Shutdown						();
	Msg								("%s %s", c_log_prefix, message);
	FlushLog						();
}

void CSession::Shutdown()
{
	// Only what this session took is given back: the development host may hold the frame loop too.
	const bool owned				= m_state != eStateIdle || m_req_open || m_borrowed_valid;
	m_req_open						= false;
	m_req_close						= false;
	m_req_reset = m_req_seek = m_req_play = m_req_pause = m_req_text = m_req_limit = m_req_live = false;
	m_limit_moved					= false;
	m_live_ended					= false;
	// A session that ends inside the held takeover frame of a return to tick 0 ends the hold too.
	if (m_hold_rest)
	{
		m_hold_rest					= false;
		g_tas_editor_hold			= FALSE;
	}
	ClearItemNotes					();
	ClearEndNotes					();
	m_paused_frames					= 0;
	m_perturb_tick					= u32(-1);
	m_lift_tick						= u32(-1);     // the lift aid belongs to one session, as the perturbation does (C-M2)
	m_lift_metres					= 0.f;
	m_text_refused					= false;
	m_foreign_stop_aid				= u32(-1);
	m_foreign_stop					= false;
	m_foreign_stop_reason.clear		();
	m_req_text_bytes.clear			();
	m_rerun							= false;
	m_text_changed					= false;
	m_compare						= false;
	m_extend						= false;
	m_target						= u32(-1);
	m_return_to						= u32(-1);
	m_text_return					= u32(-1);
	FrameSessionEnd					();     // nothing of the editor drawn any more; the shell lets the model go (TasEdFrame.cpp)
	ViewSessionEnd					();     // the actor's camera, HUD, body, overlays and volume back (TasEdView.h)
	if (!owned)
	{
		CkSessionReset				();
		return;
	}
	ReleaseProgramPause				();
	ModelOnShutdown					();
	CkSessionReset					();     // after the model's close, which reads OwnRequestsPending (TasEdCheckpoints.cpp)
	StopProgram						();
	// The ghost projectiles are torn down and the physics glue emptied at the session's end (design
	// 2026-11-27-tas-physics-prediction, 4.3).
	TasEdPhysReset					();
	if (TasEdWorldFrozen())
		TasEdWorldSetFrozen			(false);
	TasFrozenWindowsSessionEnd		();     // the frozen cursor and the windows' checkpoint copies belong to this session
	GiveBack						();     // disarms the map-switch credit of an editor boot (GiveBackGame)
	HardReloadDrop					();     // the private dead save goes with its session (plan 2026-12-05 tas-editor-hardreload-boot, H4)
	SoftReloadDrop					();     // and the private live save (design 2026-12-06-tas-editor-softreload-boot, S7)
	if (m_program)
		TASEdReleaseProgram			(m_program);
	m_program						= 0;
	m_state							= eStateIdle;
	Changed							();
}

}
