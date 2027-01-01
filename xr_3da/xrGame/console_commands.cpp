#include "stdafx.h"
#include "../xr_ioconsole.h"
#include "../LoadScreenPump.h"
#include "../xr_ioc_cmd.h"
#include "../customhud.h"
#include "../fdemorecord.h"
#include "../fdemoplay.h"
#include "../srm_demo/SRMFrameHost.h"
#include "../srm_demo/SRMDemoFacts.h"
#include "../SrmPure.h"
#include "xrMessages.h"
#include "xrserver.h"
#include "level.h"
#include "script_debugger.h"
#include "ai_debug.h"
#include "alife_simulator.h"
#include "game_cl_base.h"
#include "game_cl_single.h"
#include "game_sv_single.h"
#include "gamepersistent.h"
#include "hit.h"
#include "PHDestroyable.h"
#include "actor.h"
#include "Actor_Flags.h"
#include "customzone.h"
#include "script_engine.h"
#include "script_engine_space.h"
#include "script_process.h"
#include "xrServer_Objects.h"
#include "ui/UIMainIngameWnd.h"
#include "PhysicsGamePars.h"
#include "phworld.h"
#include "string_table.h"
#include "autosave_manager.h"
#include "ai_space.h"
#include "ai/monsters/BaseMonster/base_monster.h"
#include "game_sv_deathmatch.h"
#include "game_sv_artefacthunt.h"
#include "date_time.h"
#include "mt_config.h"
#include "ui/UIOptConCom.h"
#include "zone_effector.h"
#include "GameTask.h"
#include "MainMenu.h"
#include "saved_game_wrapper.h"
#include "level_graph.h"
#include "game_cl_base_weapon_usage_statistic.h"
#include "../resourcemanager.h"
#include "doug_lea_memory_allocator.h"
#include "cameralook.h"
#include "RegistryFuncs.h"
#include "../SpeedrunTimer.h"
#include "../TASReplayer.h"
#include "../TASReplayerEditor.h"
#include "../TASLockstep.h"
#include "../TASTrace.h"
#include "../TASLevelReload.h"
#include "tas_editor/TasTestDriver.h"
#include "tas_editor/TasEdDevHost.h"
#include "tas_editor/TasEdMeshFlags.h"
#include "tas_editor/TasEdSideContact.h"
#include "tas_editor/TasEdWorldLog.h"
#include "../Strafebot.h"
#include "HardReload.h"
#include "TasEventLog.h"
#include "../TASTestTools.h"
#include "../xr_input.h"
#include "UICursor.h"
#include "ui_base.h"
#include "xr_level_controller.h"
#include <typeinfo>
// tas_editor/TasEdSession.h; declared here alone, because that header brings the C++ standard library.
void TasEdRegisterConsoleCommands();

#include "GameSpy/GameSpy_Full.h"
#include "GameSpy/GameSpy_Patching.h"

#ifdef DEBUG
#	include "PHDebug.h"
#	include "ui/UIDebugFonts.h" 
#	include "game_graph.h"
#endif
#	include "hudmanager.h"

extern void show_smart_cast_stats		();
extern void clear_smart_cast_stats		();
extern void release_smart_cast_stats	();

extern	u64		g_qwStartGameTime;
extern	float	g_fTimeFactor;
extern	u64		g_qwEStartGameTime;

ENGINE_API
extern	float	psHUD_FOV;
extern	float	psSqueezeVelocity;
extern	int		psLUA_GCSTEP;
extern	float	g_cl_lvInterp;
extern	int		g_cl_InterpolationType; //0 - Linear, 1 - BSpline, 2 - HSpline
extern	u32		g_cl_InterpolationMaxPoints;

extern	u32		g_dwMaxCorpses;
extern	int		x_m_x;
extern	int		x_m_z;
extern	BOOL	net_cl_inputguaranteed	;
extern	BOOL	net_sv_control_hit		;
extern	int		g_dwInputUpdateDelta	;
#ifdef DEBUG
extern	BOOL	g_ShowAnimationInfo		;
extern	BOOL	g_bCalculatePing		;
#endif // DEBUG
extern	BOOL	g_b_COD_PickUpMode		;
extern	BOOL	g_bShowHitSectors		;
extern	INT		g_iWeaponRemove			;
extern	INT		g_iCorpseRemove			;
//extern	BOOL	g_bShowPlayerNames		;
extern	BOOL	g_bCollectStatisticData ;
extern	BOOL	g_bStatisticSaveAuto	;
extern	BOOL	g_SV_Disable_Auth_Check	;
extern	BOOL	g_bDebugDumpPhysicsStep	;
extern	BOOL	g_bLeaveTDemo			;
extern	ESingleGameDifficulty g_SingleGameDifficulty;
extern	BOOL	g_show_wnd_rect			;
extern	BOOL	g_show_wnd_rect2			;
extern string64	gsCDKey;
//-----------------------------------------------------------
extern	u32		g_sv_base_dwRPointFreezeTime	;
extern	BOOL	g_sv_base_bVotingEnabled		;
extern	BOOL	g_sv_mp_bSpectator_FreeFly		;
extern	BOOL	g_sv_mp_bSpectator_FirstEye		;
extern	BOOL	g_sv_mp_bSpectator_LookAt		;
extern	BOOL	g_sv_mp_bSpectator_FreeLook		;
extern	BOOL	g_sv_mp_bSpectator_TeamCamera	;
extern	BOOL	g_sv_mp_bCountParticipants		;
extern	float	g_sv_mp_fVoteQuota				;
extern	float	g_sv_mp_fVoteTime				;
extern	u32		g_sv_dm_dwForceRespawn			;
extern	s32		g_sv_dm_dwFragLimit				;
extern	s32		g_sv_dm_dwTimeLimit				;
extern	BOOL	g_sv_dm_bDamageBlockIndicators	;
extern	u32		g_sv_dm_dwDamageBlockTime		;
extern	BOOL	g_sv_dm_bAnomaliesEnabled		;
extern	u32		g_sv_dm_dwAnomalySetLengthTime	;
extern	BOOL	g_sv_dm_bPDAHunt				;
extern	u32		g_sv_dm_dwWarmUp_MaxTime		;
extern	BOOL	g_sv_dm_bDMIgnore_Money_OnBuy	;
extern	BOOL	g_sv_tdm_bAutoTeamBalance		;
extern	BOOL	g_sv_tdm_bAutoTeamSwap			;
extern	BOOL	g_sv_tdm_bFriendlyIndicators	;
extern	BOOL	g_sv_tdm_bFriendlyNames			;
extern	float	g_sv_tdm_fFriendlyFireModifier	;
extern	u32		g_sv_ah_dwArtefactRespawnDelta	;
extern	int		g_sv_ah_dwArtefactsNum			;
extern	u32		g_sv_ah_dwArtefactStayTime		;
extern	int		g_sv_ah_iReinforcementTime		;
extern	BOOL	g_sv_ah_bBearerCantSprint		;
extern	BOOL	g_sv_ah_bShildedBases			;
extern	BOOL	g_sv_ah_bAfReturnPlayersToBases ;
//---------------------Speedrun Mod Commands-----------------
BOOL  g_srm_speedometer			= 0;	
BOOL  g_srm_speedometer_draw_average	= 1;
BOOL  g_srm_speedometer_draw_horizontal	= 1;
BOOL  g_srm_speedometer_draw_accel	= 0;
BOOL  g_srm_speedometer_draw_jerk	= 0;
BOOL  g_srm_speedometer_draw_vertical	= 1;
BOOL  g_srm_speedometer_draw_distance	= 1;
BOOL  g_srm_speedometer_draw_max	= 0;
BOOL  g_srm_speedometer_draw_jump_max	= 0;
BOOL  g_srm_speedometer_draw_jump_gap	= 0;
BOOL  g_srm_speedometer_draw_jump_speed	= 0;
BOOL  g_srm_speedometer_draw_labels	= 1;
BOOL  g_srm_speedometer_log		= 0;
int   g_srm_speedometer_x		= 50;
int   g_srm_speedometer_y		= 50;
float g_srm_speedometer_size		= 2.0f;
BOOL  g_srm_show_position		= 0;
int   g_srm_show_position_x		= 50;
int   g_srm_show_position_y		= 180;
float g_srm_show_position_size		= 2.0f;

BOOL g_tas_cgaz				= 0;
BOOL g_tas_highlight_elevator_zone	= 0;

float g_tas_cgaz_length			= 7.0f;
float g_tas_cgaz_threshold		= 3.0f;
float g_tas_cgaz_width			= 0.05f;

BOOL  g_srm_timer			= 1;
BOOL  g_srm_timer_draw_map_time		= 1;
BOOL  g_srm_timer_draw_run_time		= 1;
BOOL  g_srm_timer_draw_real_time	= 1;
BOOL  g_srm_timer_draw_splits		= 1;
BOOL  g_srm_timer_splits_absolute	= 0;

int   g_srm_timer_precision		= 3;

int   g_srm_timer_x			= 0;
int   g_srm_timer_y			= 0;
float g_srm_timer_size			= 1.0f;

int   g_srm_timer_heading_color		= 0xFFFFFF;

int   g_srm_timer_run_idle_color	= 0x006400;
int   g_srm_timer_run_active_color	= 0x39FF14;

int   g_srm_timer_map_idle_color	= 0x4169E1;
int   g_srm_timer_map_active_color	= 0x00BFFF;

int   g_srm_timer_real_idle_color	= 0xFFFFFF;
int   g_srm_timer_real_active_color	= 0xFFFFFF;

int   g_srm_timer_splits_maps_color	= 0xFFFFFF;
int   g_srm_timer_splits_times_color	= 0xFFFFFF;

int   g_srm_timer_total_color		= 0xFFD700;
int   g_srm_timer_total_time_color	= 0xFFD700;
int   g_srm_timer_stutter_threshold_ms	= 0;
BOOL  g_srm_timer_log			= 0;
BOOL  g_srm_load_redraw			= 1;
extern ENGINE_API int g_load_pump_interval_ms;

class CCC_SRM_Timer_Action : public IConsole_Command
{
	public:
		enum EActionType
		{
			eStartSplit,
			eReset,
			eSkip,
			eUndo,
			eReload,
		};

	public:
		CCC_SRM_Timer_Action(LPCSTR name, EActionType action_type) :
			IConsole_Command(name),
			m_action_type(action_type)
		{
			bEmptyArgsHandled = TRUE;
		}

		virtual void Execute(LPCSTR)
		{
			switch (m_action_type) {
			case eStartSplit:
				SpeedrunTimerStartSplit();
				break;
			case eReset:
				SpeedrunTimerReset();
				break;
			case eSkip:
				SpeedrunTimerSkip();
				break;
			case eUndo:
				SpeedrunTimerUndo();
				break;
			case eReload:
				SpeedrunTimerReloadConfig();
				break;
			}
		}

		virtual void Info(TInfo& I)
		{
			strcpy(I, "no arguments");
		}

	private:
		EActionType m_action_type;
};

// srm_timer_dump [tag]: one "[srm_timer] dump" line with the timer's state in the log (SpeedrunTimer.cpp),
// for the tests. It works from the console, from the test driver and from a script's console cell.
class CCC_SRM_Timer_Dump : public IConsole_Command
{
	public:
		CCC_SRM_Timer_Dump(LPCSTR name) : IConsole_Command(name)
		{
			bEmptyArgsHandled = TRUE;
			bLowerCaseArgs = FALSE;
		}

		virtual void Execute(LPCSTR args)
		{
			// Only the first word is the tag, so the dump line stays one field per name.
			string256 tag;
			tag[0] = 0;
			if (args)
				sscanf(args, "%255s", tag);
			SpeedrunTimerDump(tag);
		}

		virtual void Info(TInfo& I)
		{
			strcpy(I, "[tag]");
		}
};

class CCC_SRM_Load_Redraw_Interval : public CCC_Integer {
public:
	CCC_SRM_Load_Redraw_Interval(LPCSTR N, int* V, int _min, int _max) : CCC_Integer(N, V, _min, _max) {}
	virtual void Save(IWriter* F) { }	// test aid: never kept across sessions
};

// The timer's event lines (begin, load_gap, split) in the log, for the tests. It is not saved: a test
// configuration that turns it on leaves nothing in user.ltx.
class CCC_SRM_Timer_Log : public CCC_Boolean {
public:
	CCC_SRM_Timer_Log(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { }
};

class CCC_TAS_Replayer_Reload : public IConsole_Command
{
public:
	CCC_TAS_Replayer_Reload(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR)
	{
		TASReplayerReloadScripts();
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "no arguments");
	}
};

// Prints the script library through the editor interface: one line per script, one per
// rejected file, then an end line with both counts.
class CCC_TAS_Replayer_List : public IConsole_Command
{
public:
	CCC_TAS_Replayer_List(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR)
	{
		static LPCSTR type_names[] = { "level", "default", "extended" };
		const u32 scripts = TASEdScriptCount();
		for (u32 i = 0; i < scripts; ++i) {
			STASEdScriptInfo info;
			if (!TASEdScriptInfo(i, info))
				continue;
			LPCSTR type = (info.type >= tasg::eScriptLevel && info.type <= tasg::eScriptExtended) ? type_names[info.type - tasg::eScriptLevel] : "-";
			if (info.type == tasg::eScriptLevel && info.reload == tasg::eReloadHard)
				type = "level_hardreload";
			else if (info.type == tasg::eScriptLevel && info.reload == tasg::eReloadSoft)
				type = "level_reload";
			Msg("[tas_replayer] script %u key=%s root=%d type=%s level=%s zone=%d autostart=%d writable=%d overrides=%d",
				i, info.key, info.root, type, info.level_key[0] ? info.level_key : "-", info.has_start_zone ? 1 : 0,
				info.autostart ? 1 : 0, info.writable ? 1 : 0, info.overrides ? 1 : 0);
		}
		const u32 rejected = TASEdRejectedCount();
		// The roots as the engine computes them; listing creates nothing.
		const xr_string roots[2] = { TASEdScriptRoot(0), TASEdScriptRoot(1) };
		for (u32 i = 0; i < rejected; ++i) {
			STASEdRejectedInfo info;
			if (!TASEdRejectedInfo(i, info))
				continue;
			LPCSTR path = info.path;
			const xr_string& root = roots[info.root ? 1 : 0];
			if (!root.empty() && !_strnicmp(path, root.c_str(), root.size()))
				path += root.size();
			Msg("[tas_replayer] rejected root=%d path=%s reason=%s", info.root, path, info.reason);
		}
		Msg("[tas_replayer] list end scripts=%u rejected=%u", scripts, rejected);
		FlushLog();
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "no arguments");
	}
};

// Writes what the replayer parses and compiles from one script file to
// $logs$\tas_dump_<name>.txt, for the grammar tests.
class CCC_TAS_Replayer_Dump : public IConsole_Command
{
public:
	CCC_TAS_Replayer_Dump(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASReplayerDump(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "<script file name>");
	}
};

class CCC_TAS_Replayer_Selftest : public IConsole_Command
{
public:
	CCC_TAS_Replayer_Selftest(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASReplayerSelftest(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "<state|swap|programs> (programs starts and stops programs in the running game)");
	}
};

class CCC_TAS_Trace_Begin : public IConsole_Command
{
public:
	CCC_TAS_Trace_Begin(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR args)
	{
		if (!args || !args[0]) {
			Msg("[tas_trace] usage: tas_trace <name>");
			return;
		}
		TASTraceArm(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "<trace name>");
	}
};

class CCC_TAS_Trace_Stop : public IConsole_Command
{
public:
	CCC_TAS_Trace_Stop(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASTraceEnd();
		TASTraceDisarm();
	}
};

class CCC_TAS_Replayer_Run : public IConsole_Command
{
public:
	CCC_TAS_Replayer_Run(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASReplayerRunScriptByName(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "[optional script file name]");
	}
};

class CCC_TAS_Replayer_Exec : public IConsole_Command
{
public:
	CCC_TAS_Replayer_Exec(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = FALSE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASReplayerExecuteInline(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "\"script fragment\"");
	}
};

// The development host of the editor's frame loop interface (tas_editor/TasEdDevHost.h). An
// action: it has no status, so it is not saved to the config file.
class CCC_TAS_EditorDev : public IConsole_Command
{
public:
	CCC_TAS_EditorDev(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR args)
	{
		TasEdDevHostCommand(args);
	}

	virtual void Info(TInfo& I)
	{
		// TInfo holds 256 characters: the forms are short, and a longer text is cut, never an error.
		_snprintf_s(I, sizeof(I), _TRUNCATE, "off | ticks k | hold n | cam dx dy dz | frozen 0|1 | contacts 0|1 | floor | floorscan r | zone | zonestats | zonebuild | contactdump 0|1 [from to] | triflags 0|1 (now %d) | triflags_poison 0|1 (now %d) | sidecontact 0|1 (now %d) | sidecontact_poison from to",
			g_tas_triflags, g_tas_triflags_poison ? 1 : 0, g_tas_sidecontact);
	}
};

// Starts the unattended test $app_data_root$\tas_tests\<name>.txt. An action: it has no
// status, so it is not saved to the config file.
class CCC_TAS_Autotest : public IConsole_Command
{
public:
	CCC_TAS_Autotest(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR args)
	{
		TasTestDriverStart(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "<test name>");
	}
};

class CCC_TAS_Replayer_Stop : public IConsole_Command
{
public:
	CCC_TAS_Replayer_Stop(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR)
	{
		TASReplayerStop();
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "no arguments");
	}
};

class CCC_TAS_Marker_Point : public IConsole_Command
{
public:
	CCC_TAS_Marker_Point(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASMarkerAddPoint(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "[x,y,z] - empty uses current actor physics position");
	}
};

class CCC_TAS_Marker_Zone : public IConsole_Command
{
public:
	CCC_TAS_Marker_Zone(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = FALSE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASMarkerAddZone(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "l,h,w,a,b or x,y,z|l,h,w,a,b");
	}
};

class CCC_TAS_Marker_Point_Change : public IConsole_Command
{
public:
	CCC_TAS_Marker_Point_Change(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = FALSE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASMarkerChangePoint(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "NUM|x,y,z");
	}
};

class CCC_TAS_Marker_Zone_Change : public IConsole_Command
{
public:
	CCC_TAS_Marker_Zone_Change(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = FALSE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASMarkerChangeZone(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "NUM|x,y,z|l,h,w,a,b or NUM|x,y,z or NUM|l,h,w,a,b");
	}
};

class CCC_TAS_Marker_List : public IConsole_Command
{
public:
	CCC_TAS_Marker_List(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR)
	{
		TASMarkerList();
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "no arguments");
	}
};

class CCC_TAS_Marker_Remove : public IConsole_Command
{
public:
	CCC_TAS_Marker_Remove(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = FALSE;
	}

	virtual void Execute(LPCSTR args)
	{
		TASMarkerRemove(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "marker id from tas_marker_list");
	}
};

class CCC_TAS_Marker_Remove_All : public IConsole_Command
{
public:
	CCC_TAS_Marker_Remove_All(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR)
	{
		TASMarkerRemoveAll();
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "no arguments");
	}
};

class CCC_TAS_Trail_Start : public IConsole_Command
{
public:
	CCC_TAS_Trail_Start(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR)
	{
		TASTrailStart();
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "no arguments");
	}
};

class CCC_TAS_Trail_Stop : public IConsole_Command
{
public:
	CCC_TAS_Trail_Stop(LPCSTR name) : IConsole_Command(name)
	{
		bEmptyArgsHandled = TRUE;
	}

	virtual void Execute(LPCSTR)
	{
		TASTrailStop();
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "no arguments");
	}
};

class CCC_TASLockstep : public CCC_Integer
{
public:
	CCC_TASLockstep(LPCSTR N, int* V, int _min, int _max) :
		CCC_Integer(N, V, _min, _max)
	{}

	virtual void Execute(LPCSTR args)
	{
		CCC_Integer::Execute(args);
		if (SrmPureInUserScope()) return;		// the value is only kept
		if (g_pGameLevel) g_pGameLevel->tas_reset_physics_phase();
		if (g_tas_lockstep > 0) {
			const double tick_ms = double(fixed_step * 1000.f * g_tas_lockstep);
			if (_abs(tick_ms - floor(tick_ms + 0.5)) > 1e-4)
				Msg("! tas_lockstep: tick of %.3f ms is not a whole millisecond; set ph_frequency so that 1000/ph_frequency*N is an integer (e.g. 100, 50, 200)", tick_ms);
		}
	}
};

class CCC_SRM_Timer_Color : public CCC_Integer
{
public:
	CCC_SRM_Timer_Color(LPCSTR N, int* V, int _min = 0, int _max = 0xFFFFFF) :
		CCC_Integer(N, V, _min, _max)
	{}

	virtual void Execute(LPCSTR args)
	{
		int parsed_value = 0;
		if (!TryParseColor(args, parsed_value)) {
			InvalidSyntax();
			return;
		}

		if (parsed_value < min || parsed_value > max) {
			InvalidSyntax();
			return;
		}

		*value = parsed_value;
	}

	virtual void Status(TStatus& S)
	{
		sprintf(S, "0x%06X", (*value) & 0x00FFFFFF);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "color as decimal, 0xRRGGBB, #RRGGBB, or R,G,B with channels in range [0,255]");
	}

private:
	static void TrimInPlace(xr_string& text)
	{
		while (!text.empty() && isspace((unsigned char)text[0]))
			text.erase(text.begin());

		while (!text.empty() && isspace((unsigned char)text[text.size() - 1]))
			text.erase(text.end() - 1);
	}

	static bool TryParseChannelTriplet(const xr_string& text, int& result)
	{
		int r = 0;
		int g = 0;
		int b = 0;
		char tail = 0;
		if (3 != sscanf(text.c_str(), " %d , %d , %d %c", &r, &g, &b, &tail) && 3 != sscanf(text.c_str(), " %d , %d , %d", &r, &g, &b))
			return false;

		if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255)
			return false;

		result = (r << 16) | (g << 8) | b;
		return true;
	}

	static bool TryParseIntegerValue(const xr_string& text, int base, int& result)
	{
		char* end_ptr = 0;
		const long parsed = strtol(text.c_str(), &end_ptr, base);
		if (!end_ptr || *end_ptr)
			return false;

		result = (int)parsed;
		return true;
	}

	static bool TryParseColor(LPCSTR args, int& result)
	{
		xr_string text = args ? args : "";
		TrimInPlace(text);
		if (text.empty())
			return false;

		if (text.find(',') != xr_string::npos)
			return TryParseChannelTriplet(text, result);

		if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
			return TryParseIntegerValue(text, 16, result);

		if (!text.empty() && text[0] == '#')
			return TryParseIntegerValue(text.substr(1), 16, result);

		return TryParseIntegerValue(text, 10, result);
	}
};


BOOL  g_tas_strafebot			= 0;	
int   g_tas_strafebot_side			= 0;
float g_tas_strafebot_kick_margin	= 0.0001f; // slightly better accel than 0.003f
float g_tas_strafebot_band_margin	= 0.0001f; // slightly better accel than 0.002f
BOOL  g_tas_strafebot_log			= TRUE;
BOOL  g_tas_strafebot_debug		= FALSE;
BOOL  g_tas_strafebot_nofrontback	= FALSE;
BOOL  g_tas_strafebot_smoothcam	= FALSE;	// display only: the render hides the bot's yaw steps (Strafebot.h)
int   g_tas_strafebot_smoothcam_fadetime = 500;	// display only: ms of game time on the ground the smooth view stays after a jump (0: switch at the landing)
// tas_stamina_mapswitch: a deterministic stamina credit on a map switch when the load time was removed from game time
// (TASStaminaMapswitch.h, CActor::net_Spawn). 0: the legacy lockstep behaviour, no credit.
BOOL  g_tas_stamina_mapswitch		= TRUE;
// tas_stamina_art_regen_true: the belt clock of the artefacts counts the game time of every update (TASArtRegen.h,
// CActor::UpdateArtefactsOnBelt), so they restore at their full rate at any frame rate or lockstep tick. 0: vanilla, which
// drops the time of the update that applies the clock (half rate in lockstep). Persists in user.ltx, so the default must stay 0.
BOOL  g_tas_stamina_art_regen_true	= FALSE;
// tas_radar_exo_loot: the dead exoskeleton stalker rad_stalker_dead on l10_radar holds a fixed loot set after each
// online instead of the random death_manager drop (alife_simulator_script.cpp). 0: the vanilla random loot.
// Persists in user.ltx, so the default must stay 0.
BOOL  g_tas_radar_exo_loot			= FALSE;
// tas_grenade_stable: the blast of the actor's own explosive on the actor is deterministic and fixed: the steepest direction
// and the strongest push (the strongest roll, the steepest direction of the measured band; its own fragments skip the
// actor), the same in the true run, the editor's live runs and the frozen prediction (design 2026-12-09-tas-grenade-stable,
// S1). 0: vanilla.
// Persists in user.ltx, so the default must stay 0.
BOOL  g_tas_grenade_stable			= FALSE;
// tas_ignore_item_collision: an item the actor drops while it is 1 has no collision with the actor's character until
// anyone takes it again (Actor_Events.cpp stamps the item, Physics.cpp NearCallback filters the pair). Setting it back
// to 0 keeps the items already dropped stamped; later drops collide as in vanilla (gunjump). 0: vanilla. Never saved
// to user.ltx (CCC_TAS_Ignore_Item_Collision), so every game start begins at 0.
BOOL  g_tas_ignore_item_collision	= FALSE;
class CCC_TAS_Ignore_Item_Collision : public CCC_Boolean {
public:
	CCC_TAS_Ignore_Item_Collision(LPCSTR N, int* V, int _min = 0, int _max = 1) : CCC_Boolean(N, V, _min, _max) { }
	virtual void Save(IWriter* F) { }	// a run stopped between 1 and 0 must not disable gunjumps in later sessions
};
// TAS, tas_ghost_bullets (design 2026-12-10-tas-ghost-bullets, D1/D4): a bullet of another sender whose ray met the actor's
// bones takes the vanilla miss branch (Level_bullet_manager_firetrace.cpp test_callback): no hit, the whine, the bullet
// flies on. 0: vanilla. Never saved to user.ltx (CCC_TAS_Ghost_Bullets), so every game start begins at 0.
BOOL  g_tas_ghost_bullets			= FALSE;
class CCC_TAS_Ghost_Bullets : public CCC_Boolean {
public:
	CCC_TAS_Ghost_Bullets(LPCSTR N, int* V, int _min = 0, int _max = 1) : CCC_Boolean(N, V, _min, _max) { }
	virtual void Save(IWriter* F) { }	// bullet immunity with no HUD marker must not carry into a later session
};





//-----------------------------------------------------------
#ifdef DEBUG
	extern	BOOL	g_SV_Force_Artefact_Spawn;
#endif

		BOOL	g_bCheckTime			= FALSE;
		int		g_dwEventDelay			= 0	;
		int		net_cl_inputupdaterate	= 50;
		Flags32	g_mt_config				= {mtLevelPath | mtDetailPath | mtObjectHandler | mtSoundPlayer | mtAiVision | mtBullets | mtLUA_GC | mtLevelSounds | mtALife};
#ifdef DEBUG
		Flags32	dbg_net_Draw_Flags		= {0};
#endif

#ifdef DEBUG
		BOOL	g_bDebugNode			= FALSE;
		u32		g_dwDebugNodeSource		= 0;
		u32		g_dwDebugNodeDest		= 0;
extern	BOOL	g_bDrawBulletHit;

		float	debug_on_frame_gather_stats_frequency	= 0.f;
#endif

int g_AI_inactive_time = 0;
Flags32 g_uCommonFlags;
enum E_COMMON_FLAGS{
	flAiUseTorchDynamicLights = 1
};

CUIOptConCom g_OptConCom;

#ifndef PURE_ALLOC
#	ifndef USE_MEMORY_MONITOR
#		define SEVERAL_ALLOCATORS
#	endif // USE_MEMORY_MONITOR
#endif // PURE_ALLOC

#ifdef SEVERAL_ALLOCATORS
	ENGINE_API 	u32 engine_lua_memory_usage	();
	extern		u32 game_lua_memory_usage	();
#endif // SEVERAL_ALLOCATORS

class CCC_MemStats : public IConsole_Command
{
public:
	CCC_MemStats(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = TRUE; };
	virtual void Execute(LPCSTR args) {
		LoadScreenPump			("memstat_pre");
		Memory.mem_compact		();
		LoadScreenPump			("memstat_compact");
		u32		_crt_heap		= mem_usage_impl((HANDLE)_get_heap_handle(),0,0);
		LoadScreenPump			("memstat_crt");
		u32		_process_heap	= mem_usage_impl(GetProcessHeap(),0,0);
		LoadScreenPump			("memstat_proc");
#ifdef SEVERAL_ALLOCATORS
		u32		_game_lua		= game_lua_memory_usage();
		u32		_engine_lua		= engine_lua_memory_usage();
		u32		_render			= ::Render->memory_usage();
#endif // SEVERAL_ALLOCATORS
		int		_eco_strings	= (int)g_pStringContainer->stat_economy			();
		int		_eco_smem		= (int)g_pSharedMemoryContainer->stat_economy	();
		u32		m_base=0,c_base=0,m_lmaps=0,c_lmaps=0;
		
		if (Device.Resources)	Device.Resources->_GetMemoryUsage	(m_base,c_base,m_lmaps,c_lmaps);
		
		log_vminfo	();
		
		Msg		("* [ D3D ]: textures[%d K]", (m_base+m_lmaps)/1024);

#ifndef SEVERAL_ALLOCATORS
		Msg		("* [x-ray]: crt heap[%d K], process heap[%d K]",_crt_heap/1024,_process_heap/1024);
#else // SEVERAL_ALLOCATORS
		Msg		("* [x-ray]: crt heap[%d K], process heap[%d K], game lua[%d K], engine lua[%d K], render[%d K]",_crt_heap/1024,_process_heap/1024,_game_lua/1024,_engine_lua/1024,_render/1024);
#endif // SEVERAL_ALLOCATORS

		Msg		("* [x-ray]: economy: strings[%d K], smem[%d K]",_eco_strings/1024,_eco_smem);

#ifdef DEBUG
		Msg		("* [x-ray]: file mapping: memory[%d K], count[%d]",g_file_mapped_memory/1024,g_file_mapped_count);
		dump_file_mappings	();
#endif // DEBUG
	}
};

// console commands
class CCC_GameDifficulty : public CCC_Token {
public:
	CCC_GameDifficulty(LPCSTR N) : CCC_Token(N,(u32*)&g_SingleGameDifficulty,difficulty_type_token)  {};
	virtual void Execute(LPCSTR args) {
		CCC_Token::Execute(args);
		if (g_pGameLevel && Level().game){
//#ifndef	DEBUG
			if (GameID() != GAME_SINGLE){
				Msg("For this game type difficulty level is disabled.");
				return;
			};
//#endif

			game_cl_Single* game		= smart_cast<game_cl_Single*>(Level().game); VERIFY(game);
			game->OnDifficultyChanged	();
		}
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"game difficulty"); 
	}
};
class CCC_Restart : public IConsole_Command {
public:
	CCC_Restart(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		if(Level().Server) {
			Level().Server->game->OnRoundEnd("GAME_restarted");
		}
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"restart game"); 
	}
};

class CCC_RestartFast : public IConsole_Command {
public:
	CCC_RestartFast(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		if(Level().Server) {
			Level().Server->game->OnRoundEnd("GAME_restarted_fast");
		}
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"restart game fast"); 
	}
};

class CCC_SwapTeams : public IConsole_Command {
public:
	CCC_SwapTeams(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		if(Level().Server && Level().Server->game) 
		{
			game_sv_ArtefactHunt* pGame = smart_cast<game_sv_ArtefactHunt *>(Level().Server->game);
			if (pGame)
			{
				pGame->SwapTeams();
				Level().Server->game->OnRoundEnd("GAME_restarted_fast");
			}			
		}
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"swap teams for artefacthunt game"); 
	}
};


class CCC_SaveStatistic : public IConsole_Command {
public:
	CCC_SaveStatistic(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		if (g_srm_frame_host && (!g_pGameLevel || !Level().game))	return;		// an srm demo has a level without a client game
		Game().m_WeaponUsageStatistic->SaveData();
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"saving statistic data"); 
	}
};
/*
class CCC_Team : public IConsole_Command {
public:
	CCC_Team(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		u32 l_team = 2;
		sscanf(args, "%d", &l_team);
		CObject *l_pObj = Level().CurrentEntity();

		CGameObject *l_pPlayer = smart_cast<CGameObject*>(l_pObj);
		if(l_pPlayer) {
			NET_Packet		P;
		//	l_pPlayer->u_EventGen		(P,GEG_PLAYER_CHANGE_TEAM,l_pPlayer->ID()	);
			l_pPlayer->u_EventGen		(P,GE_GAME_EVENT,l_pPlayer->ID()	);
			P.w_u16(GAME_EVENT_PLAYER_CHANGE_TEAM);

			P.w_u16			(u16(l_pPlayer->ID())	);
			P.w_s16			(s16(l_team));
			P.w_s16			((s16)0);
			//P.w_u32			(0);
			l_pPlayer->u_EventSend		(P);
		}
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"change team"); 
	}
};
*/
class CCC_Kill : public IConsole_Command {
public:
	CCC_Kill(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) {
		if (GameID() == GAME_SINGLE) return;
		if (Game().local_player && Game().local_player->testFlag(GAME_PLAYER_FLAG_VERY_VERY_DEAD)) return;
		CObject *l_pObj = Level().CurrentControlEntity();
		CActor *l_pPlayer = smart_cast<CActor*>(l_pObj);
		if(l_pPlayer) {
			NET_Packet		P;
			l_pPlayer->u_EventGen		(P,GE_GAME_EVENT,l_pPlayer->ID()	);
			P.w_u16(GAME_EVENT_PLAYER_KILL);
			P.w_u16			(u16(l_pPlayer->ID())	);
			l_pPlayer->u_EventSend		(P);
		}
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"player kill"); 
	}
};

class CCC_Name : public IConsole_Command {
public:
	CCC_Name(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		if (GameID() == GAME_SINGLE) return;
		if (!Game().local_player) return;
		
		string4096 NewName = "";
		sscanf	(args,"%s", NewName);
		if (!xr_strlen(NewName)) return;
		if (xr_strlen(NewName) > 17)
			NewName[17] = 0;
	
		NET_Packet		P;
		Game().u_EventGen		(P,GE_GAME_EVENT,Game().local_player->GameID);
		P.w_u16(GAME_EVENT_PLAYER_NAME);
		P.w_stringZ(NewName);
		Game().u_EventSend(P);
	}

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"player name"); 
	}
};

#ifdef DEBUG
class CCC_Dbg_NumObjects : public IConsole_Command {
public:
	CCC_Dbg_NumObjects(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		if (g_srm_frame_host && (!g_pGameLevel || !Level().Server))	return;		// net_dbg_objects over an srm demo
		u32 SVObjNum = Level().Server->GetEntitiesNum();
		xr_vector<u16>	SObjID;
		for (u32 i=0; i<SVObjNum; i++)
		{
			CSE_Abstract* pEntity = Level().Server->GetEntity(i);
			SObjID.push_back(pEntity->ID);
		};
		std::sort(SObjID.begin(), SObjID.end());

		u32 CLObjNum = Level().Objects.o_count();
		xr_vector<u16>	CObjID;
		for (i=0; i<CLObjNum; i++)
		{
			CObjID.push_back(Level().Objects.o_get_by_iterator(i)->ID());
		};
		std::sort(CObjID.begin(), CObjID.end());

		Msg("Client Objects : %d", CLObjNum);
		Msg("Server Objects : %d", SVObjNum);

		for (u32 CO= 0; CO<max(CLObjNum, SVObjNum); CO++)
		{
			if (CO < CLObjNum && CO < SVObjNum)
			{
//				CSE_Abstract* pEntity = Level().Server->GetEntity(CO);
//				char color = (Level().Objects.o_get_by_iterator(CO)->ID() == pEntity->ID) ? '-' : '!';
				CSE_Abstract* pEntity = Level().Server->ID_to_entity(SObjID[CO]);
				CObject* pObj = Level().Objects.net_Find(CObjID[CO]);
				char color = (pObj->ID() == pEntity->ID) ? '-' : '!';

				Msg("%c%4d: Client - %20s[%5d] <===> Server - %s [%d]", color, CO+1, 
					*(pObj->cNameSect()), pObj->ID(),
					pEntity->s_name.c_str(), pEntity->ID);
			}
			else
			{
				if (CO<CLObjNum)
				{
					CObject* pObj = Level().Objects.net_Find(CObjID[CO]);
					Msg("! %2d: Client - %s [%d] <===> Server - -----------------", CO+1, 
						*(pObj->cNameSect()), pObj->ID());
				}
				else
				{
					CSE_Abstract* pEntity = Level().Server->ID_to_entity(SObjID[CO]);
					Msg("! %2d: Client - ----- <===> Server - %s [%d]", CO+1, 
						pEntity->s_name.c_str(), pEntity->ID);
				}
			}
		};

		Msg("Client Objects : %d", CLObjNum);
		Msg("Server Objects : %d", SVObjNum);
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"dbg Num Objects"); 
	}
};
#endif // DEBUG

#ifndef MASTER_GOLD
class CCC_Money : public IConsole_Command {
public:
	CCC_Money(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		s32 l_money;
		if(sscanf(args, "%d", &l_money) == 1) {
			if(Level().Server) {
				u32 l_cnt = Level().Server->game->get_players_count();
				while(l_cnt--) {
					game_PlayerState *l_pPs = Level().Server->game->get_it(l_cnt);
					l_pPs->money_total = l_money;
				}
			}
		}
	}
	virtual void Info(TInfo& I) {
		strcpy(I,"give money"); 
	}
};
#endif // MASTER_GOLD

#ifdef DEBUG
class CCC_ALifePath : public IConsole_Command {
public:
	CCC_ALifePath(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		if (!ai().get_level_graph())
			Msg("! there is no graph!");
		else {
			int id1=-1, id2=-1;
			sscanf(args ,"%d %d",&id1,&id2);
			if ((-1 != id1) && (-1 != id2))
				if (_max(id1,id2) > (int)ai().game_graph().header().vertex_count() - 1)
					Msg("! there are only %d vertexes!",ai().game_graph().header().vertex_count());
				else
					if (_min(id1,id2) < 0)
						Msg("! invalid vertex number (%d)!",_min(id1,id2));
					else {
//						Sleep				(1);
//						CTimer				timer;
//						timer.Start			();
//						float				fValue = ai().m_tpAStar->ffFindMinimalPath(id1,id2);
//						Msg					("* %7.2f[%d] : %11I64u cycles (%.3f microseconds)",fValue,ai().m_tpAStar->m_tpaNodes.size(),timer.GetElapsed_ticks(),timer.GetElapsed_ms()*1000.f);
					}
			else
				Msg("! not enough parameters!");
		}
	}
};
#endif // DEBUG

class CCC_ALifeTimeFactor : public IConsole_Command {
public:
	CCC_ALifeTimeFactor(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		float id1 = 0.0f;
		sscanf(args ,"%f",&id1);
		if (id1 < EPS_L)
			Msg("Invalid time factor! (%.4f)",id1);
		else {
			if (!OnServer())
				return;

			Level().Server->game->SetGameTimeFactor(id1);
		}
	}
};

class CCC_ALifeSwitchDistance : public IConsole_Command {
public:
	CCC_ALifeSwitchDistance(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		if ((GameID() == GAME_SINGLE)  &&ai().get_alife()) {
			float id1 = 0.0f;
			sscanf(args ,"%f",&id1);
			if (id1 < 2.0f)
				Msg("Invalid online distance! (%.4f)",id1);
			else {
				NET_Packet		P;
				P.w_begin		(M_SWITCH_DISTANCE);
				P.w_float		(id1);
				Level().Send	(P,net_flags(TRUE,TRUE));
			}
		}
		else
			Log("!Not a single player game!");
	}
};

class CCC_ALifeProcessTime : public IConsole_Command {
public:
	CCC_ALifeProcessTime(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		if ((GameID() == GAME_SINGLE)  &&ai().get_alife()) {
			game_sv_Single	*tpGame = smart_cast<game_sv_Single *>(Level().Server->game);
			VERIFY			(tpGame);
			int id1 = 0;
			sscanf(args ,"%d",&id1);
			if (id1 < 1)
				Msg("Invalid process time! (%d)",id1);
			else
				tpGame->alife().set_process_time(id1);
		}
		else
			Log("!Not a single player game!");
	}
};


class CCC_ALifeObjectsPerUpdate : public IConsole_Command {
public:
	CCC_ALifeObjectsPerUpdate(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		if ((GameID() == GAME_SINGLE)  &&ai().get_alife()) {
			game_sv_Single	*tpGame = smart_cast<game_sv_Single *>(Level().Server->game);
			VERIFY			(tpGame);
			int id1 = 0;
			sscanf(args ,"%d",&id1);
			tpGame->alife().objects_per_update(id1);
		}
		else
			Log("!Not a single player game!");
	}
};

class CCC_ALifeSwitchFactor : public IConsole_Command {
public:
	CCC_ALifeSwitchFactor(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		if ((GameID() == GAME_SINGLE)  &&ai().get_alife()) {
			game_sv_Single	*tpGame = smart_cast<game_sv_Single *>(Level().Server->game);
			VERIFY			(tpGame);
			float id1 = 0;
			sscanf(args ,"%f",&id1);
			clamp(id1,.1f,1.f);
			tpGame->alife().set_switch_factor(id1);
		}
		else
			Log		("!Not a single player game!");
	}
};


//-----------------------------------------------------------------------
class CCC_DemoRecord : public IConsole_Command
{
public:

	CCC_DemoRecord(LPCSTR N) : IConsole_Command(N) {};
	virtual void Execute(LPCSTR args) {
		#ifndef	DEBUG
		if (GameID() != GAME_SINGLE) 
		{
			Msg("For this game type Demo Record is disabled.");
			return;
		};
		#endif
		Console->Hide	();
		string_path fn_; strconcat(fn_, args, ".xrdemo");
		string_path fn;
		FS.update_path(fn, "$game_saves$", fn_);

		g_pGameLevel->Cameras().AddCamEffector(xr_new<CDemoRecord> (fn));
	}
};
class CCC_DemoPlay : public IConsole_Command
{
public:
	CCC_DemoPlay(LPCSTR N) : 
	  IConsole_Command(N) 
	  { bEmptyArgsHandled = TRUE; };
	  virtual void Execute(LPCSTR args) {
		  if (0==g_pGameLevel)
		  {
			  Msg	("! There are no level(s) started");
		  } else {
			  Console->Hide			();
			  string_path			fn;
			  u32		loops	=	0;
			  LPSTR		comma	=	strchr(const_cast<LPSTR>(args), ',');
			  if (comma)	{
				  loops			=	atoi	(comma+1);
				  *comma		=	0;	//. :)
			  }
			  strconcat			(fn, args, ".xrdemo");
			  FS.update_path	(fn, "$game_saves$", fn);
			  g_pGameLevel->Cameras().AddCamEffector(xr_new<CDemoPlay> (fn, 1.0f, loops));
		  }
	  }
};

bool valid_file_name(LPCSTR file_name)
{

	LPCSTR		I = file_name;
	LPCSTR		E = file_name + xr_strlen(file_name);
	for ( ; I != E; ++I) {
		if (!strchr("/\\:*?\"<>|",*I))
			continue;

		return	(false);
	};

	return		(true);
}


#include "UIGameCustom.h"
#include "HUDManager.h"
class CCC_ALifeSave : public IConsole_Command {
public:
	CCC_ALifeSave(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) {
		
#if 0
		if (!Level().autosave_manager().ready_for_autosave()) {
			Msg		("! Cannot save the game right now!");
			return;
		}
#endif
		if(!IsGameTypeSingle()){
			Msg("for single-mode only");
			return;
		}
		if(!g_actor || !Actor()->g_Alive())
		{
			Msg("cannot make saved game because actor is dead :(");
			return;
		}

		string_path				S,S1;
		S[0]					= 0;
		sscanf					(args ,"%s",S);
		
#ifdef DEBUG
		CTimer					timer;
		timer.Start				();
#endif
		if (!xr_strlen(S)){
			strconcat			(S,Core.UserName,"_","quicksave");
			NET_Packet			net_packet;
			net_packet.w_begin	(M_SAVE_GAME);
			net_packet.w_stringZ(S);
			net_packet.w_u8		(0);
			Level().Send		(net_packet,net_flags(TRUE));
		}else{
			if(!valid_file_name(S)){
				Msg("invalid file name");
				return;
			}

			NET_Packet			net_packet;
			net_packet.w_begin	(M_SAVE_GAME);
			net_packet.w_stringZ(S);
			net_packet.w_u8		(1);
			Level().Send		(net_packet,net_flags(TRUE));
		}
#ifdef DEBUG
		Msg						("Game save overhead  : %f milliseconds",timer.GetElapsed_sec()*1000.f);
#endif
		SDrawStaticStruct* _s		= HUD().GetUI()->UIGame()->AddCustomStatic("game_saved", true);
		_s->m_endTime				= Device.fTimeGlobal+3.0f;// 3sec
		string_path					save_name;
		strconcat					(save_name,*CStringTable().translate("st_game_saved"),": ", S);
		_s->wnd()->SetText			(save_name);

		strcat					(S,".dds");
		FS.update_path			(S1,"$game_saves$",S);
		
#ifdef DEBUG
		timer.Start				();
#endif
		MainMenu()->Screenshot		(IRender_interface::SM_FOR_GAMESAVE,S1);

#ifdef DEBUG
		Msg						("Screenshot overhead : %f milliseconds",timer.GetElapsed_sec()*1000.f);
#endif
	}
};

namespace tased { void BrowserDropSessionLevel(); }	// tas_editor/TasEdBrowser.h

class CCC_ALifeLoadFrom : public IConsole_Command {
public:
	CCC_ALifeLoadFrom(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args)
	{
		if (!ai().get_alife()) {
			Log						("! ALife simulator has not been started yet");
			return;
		}

		string256					saved_game;
		saved_game[0]				= 0;
		sscanf						(args,"%s",saved_game);
		if (!xr_strlen(saved_game)) {
			Log						("! Specify file name!");
			return;
		}

		if (!CSavedGameWrapper::saved_game_exist(saved_game)) {
			Msg						("! Cannot find saved game %s",saved_game);
			return;
		}
/*     moved to level_network_messages.cpp
		CSavedGameWrapper			wrapper(args);
		if (wrapper.level_id() == ai().level_graph().level_id()) {
			if (Device.Paused())
				Device.Pause		(FALSE, TRUE, TRUE, "CCC_ALifeLoadFrom");

			Level().remove_objects	();

			game_sv_Single			*game = smart_cast<game_sv_Single*>(Level().Server->game);
			R_ASSERT				(game);
			game->restart_simulator	(saved_game);

			return;
		}
*/
		// TAS editor: the save the user loads is the user's game, not the level a session left under the
		// project browser (which is disconnected when the main menu closes over it).
		tased::BrowserDropSessionLevel();

		if(MainMenu()->IsActive())
			MainMenu()->Activate(false);

		if (Device.Paused())
			Device.Pause			(FALSE, TRUE, TRUE, "CCC_ALifeLoadFrom");

		NET_Packet					net_packet;
		net_packet.w_begin			(M_LOAD_GAME);
		net_packet.w_stringZ		(saved_game);
		Level().Send				(net_packet,net_flags(TRUE));
	}
};

class CCC_ALifeQuickLoad : public IConsole_Command {
public:
	CCC_ALifeQuickLoad(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args)
	{
		string_path					saved_game, command;
		strconcat					(saved_game, Core.UserName, "_", "quicksave");
		if (!CSavedGameWrapper::saved_game_exist(saved_game)) {
			Msg						("! Cannot find saved game %s", saved_game);
			return;
		}

		strconcat					(command, "load ", saved_game);
		Console->Execute			(command);
	}
};

// Full load of a save, then a save and quickload before the actor binder's first update: the speedrun hard reload
// (HardReload.h). No Save override, so nothing of it reaches user.ltx.
class CCC_ALifeQuickHardLoad : public IConsole_Command {
public:
	CCC_ALifeQuickHardLoad(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args)
	{
		HardReloadRequest			(args);
	}

	virtual void Info(TInfo& I)
	{
		strcpy(I, "quickhardload [save_name]");
	}
};

class CCC_FlushLog : public IConsole_Command {
public:
	CCC_FlushLog(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		FlushLog();
		Msg		("* Log file has been saved successfully!");
	}
};

class CCC_FloatBlock : public CCC_Float {
public:
	CCC_FloatBlock(LPCSTR N, float* V, float _min=0, float _max=1) :
	  CCC_Float(N,V,_min,_max)
	  {};

	  virtual void	Execute	(LPCSTR args)
	  {
#ifdef _DEBUG
		  CCC_Float::Execute(args);
#else
		  if (!g_pGameLevel || GameID() == GAME_SINGLE)
			  CCC_Float::Execute(args);
		  else
		  {
			  Msg ("! Command disabled for this type of game");
		  }
#endif
	  }
};
class CCC_Net_CL_Resync : public IConsole_Command {
public:
	CCC_Net_CL_Resync(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		Level().net_Syncronize();
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"resyncronize client"); 
	}
};

#include "game_sv_artefacthunt.h"
class CCC_ReturnToBase: public IConsole_Command {
public:
	CCC_ReturnToBase(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())						return;
		if (GameID() != GAME_ARTEFACTHUNT)		return;

		game_sv_ArtefactHunt* g = smart_cast<game_sv_ArtefactHunt*>(Level().Server->game);
		R_ASSERT(g);
		g->MoveAllAlivePlayers();
	}
};
class CCC_KickPlayer : public IConsole_Command {
public:
	CCC_KickPlayer(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())	return;
		
		char	Name[128];	Name[0]=0;
		char	Number[128]; Number[0] = 0;
		sscanf	(args,"%s %s", Name, Number);
		
		if (Name[0] == '#')
		{
			u32 Num = atol(Number);
			xrClientData *l_pC = (xrClientData*)	Level().Server->client_Get	(Num-1);
			if (!l_pC) return;
			if (Level().Server->GetServerClient() == l_pC)
			{
				Msg("! Can't disconnect server's client");
				return;
			};
			Msg("Disconnecting : %s", l_pC->ps->getName());
			Level().Server->DisconnectClient(l_pC);
			return;
		};

		u32	cnt = Level().Server->game->get_players_count();
		for(u32 it=0; it<cnt; it++)	
		{
			xrClientData *l_pC = (xrClientData*)	Level().Server->client_Get	(it);
			if (!l_pC) continue;
			if (!_stricmp(l_pC->ps->getName(), Name))
			{
				if (Level().Server->GetServerClient() == l_pC)
				{
					Msg("! Can't disconnect server's client");
					return;
				};
				Msg("Disconnecting : %s", l_pC->ps->getName());
				Level().Server->DisconnectClient(l_pC);
				return;
			}
		};

		Msg("! No such player found : %s", Name);
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Kick Player"); 
	}
};


class CCC_StartTeamMoney : public IConsole_Command {
public:
	CCC_StartTeamMoney(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())	return;

		game_sv_mp* pGameMP = smart_cast<game_sv_Deathmatch *>(Level().Server->game);
		if (!pGameMP) return;

		char Team[128] = "";
		s32 TeamMoney = 0;
		sscanf	(args,"%s %i", Team, &TeamMoney);

		if (!Team[0])
		{
			Msg("- --------------------");
			Msg("Teams start money:");
			u32 TeamCount = pGameMP->GetTeamCount();
			for (u32 i=0; i<TeamCount; i++)
			{
				TeamStruct* pTS = pGameMP->GetTeamData(i);
				if (!pTS) continue;
				Msg ("Team %d: %d", i, pTS->m_iM_Start);
			}
			Msg("- --------------------");
			return;
		}
		else
		{
			u32 TeamID = 0;
			s32 TeamStartMoney = 0;
			sscanf	(args,"%i %i", &TeamID, &TeamStartMoney);
			TeamStruct* pTS = pGameMP->GetTeamData(TeamID);
			if (pTS) 
			{
				pTS->m_iM_Start = TeamStartMoney;
			}
		}
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Set Start Team Money"); 
	}
};

class CCC_BanPlayer : public IConsole_Command {
public:
	CCC_BanPlayer(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		char	Name[128] = {0};
		char	Number[128] = {0};
		char	Time[128] = {0};
		char	Kick[128] = {0};
		sscanf	(args,"%s %s %s %s", Name, Number, Time, Kick);

		bool NeedKick = _stricmp(Kick, "kick") == NULL;
		if (!_stricmp(Time, "kick")) NeedKick = true;
		xrClientData *l_pC = NULL;
		char Address[4] = {0, 0, 0, 0};
		u32 BanTime = 0;
		bool BanByName = true;

		if (Name[0] == '#') //�������������� �� ������ ������� � ������
		{
			BanTime = atol(Time);
			u32 Num = atol(Number);
			if (Num < 1) return;
			xrClientData *pCl = (xrClientData*)	Level().Server->client_Get	(Num-1);
			if (!pCl) return;
			l_pC = pCl;
			BanByName = true;
		}
		else
		{
			if (!_stricmp(Name, "ip"))	//�������� �������� IP �����
			{
				BanTime = atol(Time);

				char a[4][4] = {0, 0, 0, 0};
				sscanf(Number, "%[^'.'].%[^'.'].%[^'.'].%s", a[0], a[1], a[2], a[3]);

				for (int i=0; i<4; i++)
				{
					Address[i] = char(atol(a[i]));
				};

				BanByName = false;
			}
			else						// ������������� �� ����� ������
			{
				BanTime = atol(Number);
				u32	cnt = Level().Server->game->get_players_count();
				for(u32 it=0; it<cnt; it++)	
				{
					xrClientData *pCl = (xrClientData*)	Level().Server->client_Get	(it);
					if (!pCl) continue;
					if (!_stricmp(pCl->ps->getName(), Name))
					{
						l_pC = pCl;
						break;
					}
				};
				BanByName = true;
			};
		};

		if (l_pC && BanByName)
		{
			if (l_pC != Level().Server->GetServerClient())
			{
				Msg("Player %s Banned%s", l_pC->ps->getName(), (NeedKick)? " and Kicked!" : "!");
				Level().Server->BanClient(l_pC, BanTime);
			}
			else
			{
				Msg("! Can't Ban server's client");
			};
		}

		if (!BanByName)
		{
			Msg("Address %i.%i.%i.%i Banned%s", 
				unsigned char(Address[0]), 
				unsigned char(Address[1]), 
				unsigned char(Address[2]), 
				unsigned char(Address[3]), 
				(NeedKick)? " and Kicked!" : "!");
			Level().Server->BanAddress(Address, BanTime);
		};

		if (NeedKick) 
		{
			if (l_pC && BanByName && (l_pC != Level().Server->GetServerClient())) Level().Server->DisconnectClient(l_pC);
			if (!BanByName) Level().Server->DisconnectAddress(Address);
		};
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Ban Player"); 
	}
};
class CCC_ListPlayers : public IConsole_Command {
public:
	CCC_ListPlayers(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())	return;
		
		u32	cnt = Level().Server->game->get_players_count();
		Msg("------------------------");
		Msg("- Total Players : %d", cnt);
		for(u32 it=0; it<cnt; it++)	
		{
			xrClientData *l_pC = (xrClientData*)	Level().Server->client_Get	(it);
			if (!l_pC) continue;
			char Address[4];
			DWORD dwPort = 0;
			Level().Server->GetClientAddress(l_pC->ID, Address, &dwPort);
			Msg("%d : %s - %i.%i.%i.%i:%i", it+1, l_pC->ps->getName(),
				unsigned char(Address[0]), 
				unsigned char(Address[1]), 
				unsigned char(Address[2]), 
				unsigned char(Address[3]),
				dwPort);
		};
		Msg("------------------------");
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"List Players"); 
	}
};

class CCC_GetServerAddress : public IConsole_Command {
public:
	CCC_GetServerAddress(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		char sAddress[4];
		DWORD dwPort = 0;
		
		
		Level().GetServerAddress(sAddress, &dwPort);
		

		Msg("Server Address - %i.%i.%i.%i:%i",
			unsigned char(sAddress[0]), 
			unsigned char(sAddress[1]), 
			unsigned char(sAddress[2]), 
			unsigned char(sAddress[3]),
			dwPort);
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"List Players"); 
	}
};

class CCC_AddMap : public IConsole_Command {
public:
	CCC_AddMap(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		char	MapName[256] = {0};
		sscanf	(args,"%s", MapName);

		if (g_srm_frame_host && (!g_pGameLevel || !Level().Server))	return;		// sv_addmap over an srm demo
		Level().Server->game->MapRotation_AddMap(MapName);
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Adds map to map rotation list"); 
	}
};

class CCC_NextMap : public IConsole_Command {
public:
	CCC_NextMap(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())	return;

		Level().Server->game->OnNextMap();
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Switch to Next Map in map rotation list"); 
	}
};

class CCC_PrevMap : public IConsole_Command {
public:
	CCC_PrevMap(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())	return;

		Level().Server->game->OnPrevMap();
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Switch to Previous Map in map rotation list"); 
	}
};

class CCC_AnomalySet : public IConsole_Command {
public:
	CCC_AnomalySet(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())	return;
		if (GameID() == GAME_SINGLE) return;

		game_sv_Deathmatch* gameDM = smart_cast<game_sv_Deathmatch *>(Level().Server->game);
		if (!gameDM) return;

		char	AnomalySet[256];		
		sscanf	(args,"%s", AnomalySet);
		gameDM->StartAnomalies(atol(AnomalySet));
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Activating pointed Anomaly set"); 
	}
};

extern void SrmPureWeatherByCommand(BOOL by_command);	// SrmPureStock.cpp

class CCC_SetWeather : public IConsole_Command {
public:
	CCC_SetWeather(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		if (!g_pGamePersistent) return;
		if (!OnServer())	return;

		char	weather_name[256] = "";		
		sscanf	(args,"%s", weather_name);
		if (!weather_name[0]) return;
		g_pGamePersistent->Environment().SetWeather(weather_name);		
		SrmPureWeatherByCommand	(TRUE);
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Set new weather"); 
	}
};

class CCC_ChangeLevelGameType : public IConsole_Command {
public:
	CCC_ChangeLevelGameType(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())	return;
		char	LevelName[256];	LevelName[0]=0;
		char	GameType[256];	GameType[0]=0;
		sscanf	(args,"%s %s", LevelName, GameType);
		//  [7/5/2005]
		if (!xr_strcmp(GameType, "dm")) sprintf(GameType, "deathmatch");
		if (!xr_strcmp(GameType, "tdm")) sprintf(GameType, "teamdeathmatch");
		if (!xr_strcmp(GameType, "ah")) sprintf(GameType, "artefacthunt");
		//  [7/5/2005]
		if (xr_strcmp(GameType, "deathmatch"))
			if (xr_strcmp(GameType, "teamdeathmatch"))
				if (xr_strcmp(GameType, "artefacthunt"))
				{
					Msg ("! Unknown gametype - %s", GameType);
					return;
				};

		NET_Packet P;
		P.w_begin(M_CHANGE_LEVEL_GAME);
		P.w_stringZ(LevelName);
		P.w_stringZ(GameType);
		Level().Send(P);
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Changing level and game type"); 
	}
};

class CCC_ChangeGameType : public CCC_ChangeLevelGameType {
public:
	CCC_ChangeGameType(LPCSTR N) : CCC_ChangeLevelGameType(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{

		if (!OnServer())	return;

		char	GameType[256];	GameType[0]=0;
		sscanf	(args,"%s", GameType);

		char	argsNew[1024];
		sprintf(argsNew, "%s %s", Level().name().c_str(), GameType);

		CCC_ChangeLevelGameType::Execute((LPCSTR)argsNew);
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Changing Game Type"); 
	};
};

class CCC_ChangeLevel : public CCC_ChangeLevelGameType {
public:
	CCC_ChangeLevel(LPCSTR N) : CCC_ChangeLevelGameType(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer())	return;

		char	LevelName[256];	LevelName[0]=0;
		sscanf	(args,"%s", LevelName);

		char	argsNew[1024];
		sprintf(argsNew, "%s %s", LevelName, Level().Server->game->type_name());

		CCC_ChangeLevelGameType::Execute((LPCSTR)argsNew);
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Changing Game Type"); 
	}
};

class CCC_Vote_Start : public IConsole_Command {
public:
	CCC_Vote_Start(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR args) 
	{
		if (GameID() == GAME_SINGLE)
		{
			Msg("! Only for multiplayer games!");
			return;
		}

		if (!Game().IsVotingEnabled())
		{
			Msg("! Voting is disabled by server!");
			return;
		}
		if (Game().IsVotingActive())
		{
			Msg("! There is voting already!");
			return;
		}

		if (Game().Phase() != GAME_PHASE_INPROGRESS)
		{
			Msg("! Voting is allowed only when game is in progress!");
			return;
		};

		Game().SendStartVoteMessage(args);		
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Starts Voting"); 
	};
};

class CCC_Vote_Stop : public IConsole_Command {
public:
	CCC_Vote_Stop(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		if (!OnServer()) return;

		if (Level().Server->game->Type() == GAME_SINGLE)
		{
			Msg("! Only for multiplayer games!");
			return;
		}

		if (!Level().Server->game->IsVotingEnabled())
		{
			Msg("! Voting is disabled by server!");
			return;
		}

		if (!Level().Server->game->IsVotingActive())
		{
			Msg("! Currently there is no active voting!");
			return;
		}

		if (Level().Server->game->Phase() != GAME_PHASE_INPROGRESS)
		{
			Msg("! Voting is allowed only when game is in progress!");
			return;
		};

		Level().Server->game->OnVoteStop();
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Stops Current Voting"); 
	};
};

class CCC_Vote_Yes : public IConsole_Command {
public:
	CCC_Vote_Yes(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		if (GameID() == GAME_SINGLE)
		{
			Msg("! Only for multiplayer games!");
			return;
		}

		if (!Game().IsVotingEnabled())
		{
			Msg("! Voting is disabled by server!");
			return;
		}

		if (!Game().IsVotingActive())
		{
			Msg("! Currently there is no active voting!");
			return;
		}

		if (Game().Phase() != GAME_PHASE_INPROGRESS)
		{
			Msg("! Voting is allowed only when game is in progress!");
			return;
		};

		Game().SendVoteYesMessage();
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Vote Yes"); 
	};
};

class CCC_Vote_No : public IConsole_Command {
public:
	CCC_Vote_No(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) 
	{
		if (GameID() == GAME_SINGLE)
		{
			Msg("! Only for multiplayer games!");
			return;
		}

		if (!Game().IsVotingEnabled())
		{
			Msg("! Voting is disabled by server!");
			return;
		}

		if (!Game().IsVotingActive())
		{
			Msg("! Currently there is no active voting!");
			return;
		}

		if (Game().Phase() != GAME_PHASE_INPROGRESS)
		{
			Msg("! Voting is allowed only when game is in progress!");
			return;
		};

		Game().SendVoteNoMessage();
	};

	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"Vote No"); 
	};
};

class CCC_SV_Integer : public CCC_Integer {
public:
	CCC_SV_Integer(LPCSTR N, int* V, int _min=0, int _max=999) :
	  CCC_Integer(N,V,_min,_max)  {};

	  virtual void	Execute	(LPCSTR args)
	  {
		  CCC_Integer::Execute(args);
		  if (g_pGameLevel && (!g_srm_frame_host || Level().Server))		// an srm demo has a level without a server
		  {
			  Level().Server->game->signal_Syncronize();
		  };
	  }
};

class CCC_SV_Float : public CCC_Float {
public:
	CCC_SV_Float(LPCSTR N, float* V, float _min=0, float _max=1) :
	  CCC_Float(N,V,_min,_max) {};

	  virtual void	Execute	(LPCSTR args)
	  {
		  CCC_Float::Execute(args);
		  if (g_pGameLevel && (!g_srm_frame_host || Level().Server))		// CCC_SV_Float: as above
		  {
			  Level().Server->game->signal_Syncronize();
		  };
	  }
};

class CCC_Net_CL_InputUpdateRate : public CCC_Integer {
protected:
	int		*value_blin;
public:
	CCC_Net_CL_InputUpdateRate(LPCSTR N, int* V, int _min=0, int _max=999) :
	  CCC_Integer(N,V,_min,_max),
		  value_blin(V)
	  {};

	  virtual void	Execute	(LPCSTR args)
	  {
		  CCC_Integer::Execute(args);
		  if ((*value_blin > 0) && g_pGameLevel)
		  {
			  g_dwInputUpdateDelta = 1000/(*value_blin);
		  };
	  }
};

class CCC_AuthCheck : public CCC_Integer {
public:
	CCC_AuthCheck(LPCSTR N, int* V, int _min=0, int _max=999) :
	  CCC_Integer(N,V,_min,_max)
	  {};

	  virtual void	Save	(IWriter *F)	{};
};


class CCC_Net_CL_ClearStats : public IConsole_Command {
public:
	CCC_Net_CL_ClearStats(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		Level().ClearStatistic();
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"clear client net statistic"); 
	}
};

class CCC_Net_SV_ClearStats : public IConsole_Command {
public:
	CCC_Net_SV_ClearStats(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		if (g_srm_frame_host && (!g_pGameLevel || !Level().Server))	return;		// likewise: an srm demo
		Level().Server->ClearStatistic();
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"clear server net statistic"); 
	}
};

#if 1//ndef MASTER_GOLD
class CCC_Script : public IConsole_Command {
public:
	CCC_Script(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) {
		string256	S;
		S[0]		= 0;
		sscanf		(args ,"%s",S);
		if (!xr_strlen(S))
			Log("* Specify script name!");
		else {
			// rescan pathes
			FS_Path* P = FS.get_path("$game_scripts$");
			P->m_Flags.set	(FS_Path::flNeedRescan,TRUE);
			FS.rescan_pathes();
			// run script
			if (ai().script_engine().script_process(ScriptEngine::eScriptProcessorLevel))
				ai().script_engine().script_process(ScriptEngine::eScriptProcessorLevel)->add_script(S,false,true);
		}
	}
};

class CCC_ScriptCommand : public IConsole_Command {
public:
	CCC_ScriptCommand	(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void	Execute				(LPCSTR args) {
		if (!xr_strlen(args))
			Log("* Specify string to run!");
		else {
#if 1
			if (ai().script_engine().script_process(ScriptEngine::eScriptProcessorLevel))
				ai().script_engine().script_process(ScriptEngine::eScriptProcessorLevel)->add_script(args,true,true);
#else
			string4096		S;
			shared_str		m_script_name = "console command";
			sprintf			(S,"%s\n",args);
			int				l_iErrorCode = luaL_loadbuffer(ai().script_engine().lua(),S,xr_strlen(S),"@console_command");
			if (!l_iErrorCode) {
				l_iErrorCode = lua_pcall(ai().script_engine().lua(),0,0,0);
				if (l_iErrorCode) {
					ai().script_engine().print_output(ai().script_engine().lua(),*m_script_name,l_iErrorCode);
					return;
				}
			}
			else {
				ai().script_engine().print_output(ai().script_engine().lua(),*m_script_name,l_iErrorCode);
				return;
			}
#endif
		}
	}
};
#endif // MASTER_GOLD

#ifdef DEBUG

class CCC_DrawGameGraphAll : public IConsole_Command {
public:
				 CCC_DrawGameGraphAll	(LPCSTR N) : IConsole_Command(N)
	{
		bEmptyArgsHandled = true;
	}

	virtual void Execute				(LPCSTR args)
	{
		if (!ai().get_level_graph())
			return;

		ai().level_graph().setup_current_level	(-1);
	}
};

class CCC_DrawGameGraphCurrent : public IConsole_Command {
public:
				 CCC_DrawGameGraphCurrent	(LPCSTR N) : IConsole_Command(N)
	{
		bEmptyArgsHandled = true;
	}

	virtual void Execute					(LPCSTR args)
	{
		if (!ai().get_level_graph())
			return;

		ai().level_graph().setup_current_level	(
			ai().level_graph().level_id()
		);
	}
};

class CCC_DrawGameGraphLevel : public IConsole_Command {
public:
				 CCC_DrawGameGraphLevel	(LPCSTR N) : IConsole_Command(N)
	{
	}

	virtual void Execute					(LPCSTR args)
	{
		if (!ai().get_level_graph())
			return;

		string256			S;
		S[0]				= 0;
		sscanf				(args,"%s",S);

		if (!*S) {
			ai().level_graph().setup_current_level	(-1);
			return;
		}

		const GameGraph::SLevel	*level = ai().game_graph().header().level(S,true);
		if (!level) {
			Msg				("! There is no level %s in the game graph",S);
			return;
		}

		ai().level_graph().setup_current_level	(level->id());
	}
};

class CCC_ScriptDbg : public IConsole_Command {
public:
	CCC_ScriptDbg(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) {
		
		if(strstr(cName,"script_debug_break")==cName ){
		
		CScriptDebugger* d = ai().script_engine().debugger();
		if(d){
			if(d->Active())
				d->initiateDebugBreak();
			else
				Msg("Script debugger not active.");
		}else
			Msg("Script debugger not present.");
		}
		else if(strstr(cName,"script_debug_stop")==cName ){
			ai().script_engine().stopDebugger();
		}
		else if(strstr(cName,"script_debug_restart")==cName ){
			ai().script_engine().restartDebugger();
		};
	};
	

	virtual void	Info	(TInfo& I)		
	{
		if(strstr(cName,"script_debug_break")==cName )
			strcpy(I,"initiate script debugger [DebugBreak] command"); 

		else if(strstr(cName,"script_debug_stop")==cName )
			strcpy(I,"stop script debugger activity"); 

		else if(strstr(cName,"script_debug_restart")==cName )
			strcpy(I,"restarts script debugger or start if no script debugger presents"); 
	}
};

class CCC_DumpInfos : public IConsole_Command {
public:
	CCC_DumpInfos	(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void	Execute				(LPCSTR args) {
		CActor* A =smart_cast<CActor*>(Level().CurrentEntity());
		if(A)
			A->DumpInfo();
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"dumps all infoportions that actor have"); 
	}
};
#include "map_manager.h"
class CCC_DumpMap : public IConsole_Command {
public:
	CCC_DumpMap	(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void	Execute				(LPCSTR args) {
		Level().MapManager().Dump();
	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"dumps all currentmap locations"); 
	}

};

#include "alife_graph_registry.h"
class CCC_DumpCreatures : public IConsole_Command {
public:
	CCC_DumpCreatures	(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void	Execute				(LPCSTR args) {
		
		typedef CSafeMapIterator<ALife::_OBJECT_ID,CSE_ALifeDynamicObject>::_REGISTRY::const_iterator const_iterator;

		const_iterator I = ai().alife().graph().level().objects().begin();
		const_iterator E = ai().alife().graph().level().objects().end();
		for ( ; I != E; ++I) {
			CSE_ALifeCreatureAbstract *obj = smart_cast<CSE_ALifeCreatureAbstract *>(I->second);
			if (obj) {
				Msg("\"%s\",",obj->name_replace());
			}
		}		

	}
	virtual void	Info	(TInfo& I)		
	{
		strcpy(I,"dumps all creature names"); 
	}

};



class CCC_DebugFonts : public IConsole_Command {
public:
	CCC_DebugFonts (LPCSTR N) : IConsole_Command(N) {bEmptyArgsHandled = true; }
	virtual void Execute				(LPCSTR args) {
		HUD().GetUI()->StartStopMenu( xr_new<CUIDebugFonts>(), true);		
	}
};

class CCC_DebugNode : public IConsole_Command {
public:
	CCC_DebugNode(LPCSTR N) : IConsole_Command(N)  { };

	virtual void Execute(LPCSTR args) {

		string128 param1, param2;
		_GetItem(args,0,param1,' ');
		_GetItem(args,1,param2,' ');

		u32 value1;
		u32 value2;
		
		sscanf(param1,"%u",&value1);
		sscanf(param2,"%u",&value2);
		
		if ((value1 > 0) && (value2 > 0)) {
			g_bDebugNode		= TRUE;
			g_dwDebugNodeSource	= value1;
			g_dwDebugNodeDest	= value2;
		} else {
			g_bDebugNode = FALSE;
		}
	}
};

class CCC_ShowMonsterInfo : public IConsole_Command {
public:
				CCC_ShowMonsterInfo(LPCSTR N) : IConsole_Command(N)  { };

	virtual void Execute(LPCSTR args) {

		string128 param1, param2;
		_GetItem(args,0,param1,' ');
		_GetItem(args,1,param2,' ');

		CObject			*obj = Level().Objects.FindObjectByName(param1);
		CBaseMonster	*monster = smart_cast<CBaseMonster *>(obj);
		if (!monster)	return;
		
		u32				value2;
		
		sscanf			(param2,"%u",&value2);
		monster->set_show_debug_info (u8(value2));
	}
};
class CCC_DbgPhTrackObj : public IConsole_Command {
public:
	CCC_DbgPhTrackObj(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args/**/) {
			ph_dbg_draw_mask1.set(ph_m1_DbgTrackObject,TRUE);
			PH_DBG_SetTrackObject(args);
			//CObject* O= Level().Objects.FindObjectByName(args);
			//if(O)
			//{
			//	PH_DBG_SetTrackObject(*(O->cName()));
			//	ph_dbg_draw_mask1.set(ph_m1_DbgTrackObject,TRUE);
			//}

		}
	
	//virtual void	Info	(TInfo& I)		
	//{
	//	strcpy(I,"restart game fast"); 
	//}
};
#endif

class CCC_PHIterations : public CCC_Integer {
public:
		CCC_PHIterations(LPCSTR N) :
		CCC_Integer(N,&phIterations,5,50)
		{};
	  virtual void	Execute	(LPCSTR args)
	  {
		  CCC_Integer::Execute	(args);
		  if (SrmPureInUserScope())	return;		// the value is only kept
		  dWorldSetQuickStepNumIterations(NULL,phIterations);
	  }
};

#ifdef DEBUG
class CCC_PHGravity : public IConsole_Command {
public:
		CCC_PHGravity(LPCSTR N) :
		IConsole_Command(N)
		{};
	  virtual void	Execute	(LPCSTR args)
	  {
		  if(!ph_world)	return;
#ifndef DEBUG
		  if (g_pGameLevel && Level().game && GameID() != GAME_SINGLE)
		  {
			  Msg("Command is not available in Multiplayer");
			  return;
		  }
#endif
		  ph_world->SetGravity(float(atof(args)));
	  }
	  virtual void	Status	(TStatus& S)
	{	
		if(ph_world)
			sprintf	(S,"%3.5f",ph_world->Gravity());
		else
			sprintf	(S,"%3.5f",default_world_gravity);
		while	(xr_strlen(S) && ('0'==S[xr_strlen(S)-1]))	S[xr_strlen(S)-1] = 0;
	}
	
};
#endif // DEBUG

class CCC_PHFps : public IConsole_Command {
public:
	CCC_PHFps(LPCSTR N) :
	  IConsole_Command(N)
	  {};
	  virtual void	Execute	(LPCSTR args)
	  {
		  CPHWorld::SetStep(1.f/float(atof(args)));
	  }
	  virtual void	Status	(TStatus& S)
	  {	
		 	sprintf	(S,"%3.5f",1.f/fixed_step);	  
	  }

};

#ifdef DEBUG
extern void print_help(lua_State *L);

struct CCC_LuaHelp : public IConsole_Command {
	CCC_LuaHelp(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };

	virtual void Execute(LPCSTR args) {
		print_help(ai().script_engine().lua());
	}
};

struct CCC_ShowSmartCastStats : public IConsole_Command {
	CCC_ShowSmartCastStats(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };

	virtual void Execute(LPCSTR args) {
		show_smart_cast_stats();
	}
};

struct CCC_ClearSmartCastStats : public IConsole_Command {
	CCC_ClearSmartCastStats(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };

	virtual void Execute(LPCSTR args) {
		clear_smart_cast_stats();
	}
};
#endif

#if 1//ndef MASTER_GOLD
#	include "game_graph.h"
struct CCC_JumpToLevel : public IConsole_Command {
	CCC_JumpToLevel(LPCSTR N) : IConsole_Command(N)  {};

	virtual void Execute(LPCSTR args) {
		if (!ai().get_alife()) {
			Msg				("! ALife simulator is needed to perform specified command!");
			return;
		}
		string256		level;
		sscanf(args,"%s",level);

		GameGraph::LEVEL_MAP::const_iterator	I = ai().game_graph().header().levels().begin();
		GameGraph::LEVEL_MAP::const_iterator	E = ai().game_graph().header().levels().end();
		for ( ; I != E; ++I)
			if (!xr_strcmp((*I).second.name(),level)) {
				ai().alife().jump_to_level(level);
				return;
			}
		Msg							("! There is no level \"%s\" in the game graph!",level);
	}
};
#endif // MASTER_GOLD

#include "GamePersistent.h"


class CCC_MainMenu : public IConsole_Command {
public:
	CCC_MainMenu(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR args) {

		bool bWhatToDo = TRUE;
		if( 0==xr_strlen(args) ){
			bWhatToDo = !MainMenu()->IsActive();
		};

		if( EQ(args,"on")||EQ(args,"1") )
			bWhatToDo = TRUE;

		if( EQ(args,"off")||EQ(args,"0") )
			bWhatToDo = FALSE;

		MainMenu()->Activate( bWhatToDo );
	}
};

struct CCC_StartTimeSingle : public IConsole_Command {
	CCC_StartTimeSingle(LPCSTR N) : IConsole_Command(N) {};
	virtual void	Execute	(LPCSTR args)
	{
		u32 year = 1, month = 1, day = 1, hours = 0, mins = 0, secs = 0, milisecs = 0;
		sscanf				(args,"%d.%d.%d %d:%d:%d.%d",&year,&month,&day,&hours,&mins,&secs,&milisecs);
		year				= _max(year,1);
		month				= _max(month,1);
		day					= _max(day,1);
		g_qwStartGameTime	= generate_time	(year,month,day,hours,mins,secs,milisecs);

		if (!g_pGameLevel)
			return;

		if (!Level().Server)
			return;

		if (!Level().Server->game)
			return;

		Level().Server->game->SetGameTimeFactor(g_qwStartGameTime,g_fTimeFactor);
	}

	virtual void	Status	(TStatus& S)
	{
		u32 year = 1, month = 1, day = 1, hours = 0, mins = 0, secs = 0, milisecs = 0;
		split_time	(g_qwStartGameTime, year, month, day, hours, mins, secs, milisecs);
		sprintf		(S,"%d.%d.%d %d:%d:%d.%d",year,month,day,hours,mins,secs,milisecs);
	}
};

struct CCC_TimeFactorSingle : public CCC_Float {
	CCC_TimeFactorSingle(LPCSTR N, float* V, float _min=0.f, float _max=1.f) : CCC_Float(N,V,_min,_max) {};

	virtual void	Execute	(LPCSTR args)
	{
		CCC_Float::Execute	(args);
		
		if (!g_pGameLevel)
			return;

		if (!Level().Server)
			return;

		if (!Level().Server->game)
			return;

		Level().Server->game->SetGameTimeFactor(g_fTimeFactor);
	}
};

struct CCC_StartTimeEnvironment: public IConsole_Command {
	CCC_StartTimeEnvironment(LPCSTR N) : IConsole_Command(N) {};
	virtual void	Execute	(LPCSTR args)
	{
		u32 year = 1, month = 1, day = 1, hours = 0, mins = 0, secs = 0, milisecs = 0;
		
		sscanf				(args,"%d:%d:%d.%d",&hours,&mins,&secs,&milisecs);
		u64 NewTime	= generate_time	(year,month,day,hours,mins,secs,milisecs);

		if (!g_pGameLevel)
			return;

		if (!Level().Server)
			return;

		if (!Level().Server->game)
			return;

		Level().Server->game->SetEnvironmentGameTimeFactor(NewTime,g_fTimeFactor);
		Level().Server->game->SetGameTimeFactor(NewTime,g_fTimeFactor);
	}
};
#ifdef DEBUG
class CCC_RadioGroupMask2;
class CCC_RadioMask :public CCC_Mask
{
	CCC_RadioGroupMask2		*group;
public:
	CCC_RadioMask(LPCSTR N, Flags32* V, u32 M):
	  CCC_Mask(N,V,M)
	 {
		group=NULL;
	 }
		void	SetGroup	(CCC_RadioGroupMask2		*G)
	{
		group=G													;
	}
virtual	void	Execute		(LPCSTR args)						;
	
IC		void	Set			(BOOL V)
	  {
		  value->set(mask,V)									;
	  }

};

class CCC_RadioGroupMask2 
{
	CCC_RadioMask *mask0;
	CCC_RadioMask *mask1;
public:
	CCC_RadioGroupMask2(CCC_RadioMask *m0,CCC_RadioMask *m1)
	  {
		mask0=m0;mask1=m1;
		mask0->SetGroup(this);
		mask1->SetGroup(this);
	  }
	void	Execute	(CCC_RadioMask& m,LPCSTR args)
	{
		BOOL value=m.GetValue();
		if(value)
		{
			mask0->Set(!value);mask1->Set(!value);
		}
		m.Set(value);
	}
};


void	CCC_RadioMask::Execute	(LPCSTR args)
{
	CCC_Mask::Execute(args);
	VERIFY2(group,"CCC_RadioMask: group not set");
	group->Execute(*this,args);
}

#define CMD_RADIOGROUPMASK2(p1,p2,p3,p4,p5,p6)		\
{\
static CCC_RadioMask x##CCC_RadioMask1(p1,p2,p3);		Console->AddCommand(&x##CCC_RadioMask1);\
static CCC_RadioMask x##CCC_RadioMask2(p4,p5,p6);		Console->AddCommand(&x##CCC_RadioMask2);\
static CCC_RadioGroupMask2 x##CCC_RadioGroupMask2(&x##CCC_RadioMask1,&x##CCC_RadioMask2);\
}

struct CCC_DbgBullets : public CCC_Integer {
	CCC_DbgBullets(LPCSTR N, int* V, int _min=0, int _max=999) : CCC_Integer(N,V,_min,_max) {};

	virtual void	Execute	(LPCSTR args)
	{
		extern FvectorVec g_hit[];
		g_hit[0].clear();
		g_hit[1].clear();
		g_hit[2].clear();
		CCC_Integer::Execute	(args);
	}
};

#include "attachable_item.h"
#include "attachment_owner.h"
class CCC_TuneAttachableItem : public IConsole_Command
{
public		:
	CCC_TuneAttachableItem(LPCSTR N):IConsole_Command(N){};
	virtual void	Execute	(LPCSTR args)
	{
		if( CAttachableItem::m_dbgItem){
			CAttachableItem::m_dbgItem = NULL;	
			Msg("CCC_TuneAttachableItem switched to off");
			return;
		};

		CObject* obj = Level().CurrentViewEntity();	VERIFY(obj);
		CAttachmentOwner* owner = smart_cast<CAttachmentOwner*>(obj);
		shared_str ssss = args;
		CAttachableItem* itm = owner->attachedItem(ssss);
		if(itm){
			CAttachableItem::m_dbgItem = itm;
			Msg("CCC_TuneAttachableItem switched to ON for [%s]",args);
		}else
			Msg("CCC_TuneAttachableItem cannot find attached item [%s]",args);
	}

	virtual void	Info	(TInfo& I)
	{	
		sprintf(I,"allows to change bind rotation and position offsets for attached item, <section_name> given as arguments");
	}
};

class CCC_Crash : public IConsole_Command {
public:
	CCC_Crash(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR /**args/**/) {
		VERIFY3					(false,"This is a test crash","Do not post it as a bug");
		int						*pointer = 0;
		*pointer				= 0;
	}
};

#ifdef DEBUG_MEMORY_MANAGER

class CCC_MemAllocShowStats : public IConsole_Command {
public:
	CCC_MemAllocShowStats(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR) {
		mem_alloc_show_stats	();
	}
};

class CCC_MemAllocClearStats : public IConsole_Command {
public:
	CCC_MemAllocClearStats(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR) {
		mem_alloc_clear_stats	();
	}
};

#endif // DEBUG_MEMORY_MANAGER

class CCC_DumpModelBones : public IConsole_Command {
public:
	CCC_DumpModelBones	(LPCSTR N) : IConsole_Command(N)
	{
	}
	
	virtual void Execute(LPCSTR arguments)
	{
		if (!arguments || !*arguments) {
			Msg					("! no arguments passed");
			return;
		}

		string512				name;
		string512				fn;

		if (0==strext(arguments))
			strconcat			(name,arguments,".ogf");
		else
			strcpy				(name,arguments);

		if (!FS.exist(arguments) && !FS.exist(fn, "$level$", name) && !FS.exist(fn, "$game_meshes$", name)) {
			Msg					("! Cannot find visual \"%s\"",arguments);
			return;
		}

		IRender_Visual			*visual = Render->model_Create(arguments);
		CKinematics				*kinematics = smart_cast<CKinematics*>(visual);
		if (!kinematics) {
			Render->model_Delete(visual);
			Msg					("! Invalid visual type \"%s\" (not a CKinematics)",arguments);
			return;
		}

		Msg						("bones for model \"%s\"",arguments);
		for (u16 i=0, n=kinematics->LL_BoneCount(); i<n; ++i)
			Msg					("%s",*kinematics->LL_GetData(i).name);
		
		Render->model_Delete	(visual);
	}
};

extern void show_animation_stats	();

class CCC_ShowAnimationStats : public IConsole_Command {
public:
	CCC_ShowAnimationStats(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR)
	{
		show_animation_stats	();
	}
};

#endif // DEBUG

class CCC_DumpObjects : public IConsole_Command {
public:
	CCC_DumpObjects(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR)
	{
		Level().Objects.dump_all_objects();
	}
};

class CCC_GSCheckForUpdates : public IConsole_Command {
public:
	CCC_GSCheckForUpdates(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = true; };
	virtual void Execute(LPCSTR arguments)
	{
		if (!MainMenu()) return;
		/*
		CGameSpy_Available GSA;
		shared_str result_string;
		if (!GSA.CheckAvailableServices(result_string))
		{
			Msg(*result_string);
//			return;
		};
		CGameSpy_Patching GameSpyPatching;
		*/
		bool InformOfNoPatch = true;
		if (arguments && *arguments) {
			int bInfo = 1;
			sscanf	(arguments,"%d", &bInfo);
			InformOfNoPatch = (bInfo != 0);
		}
		
//		GameSpyPatching.CheckForPatch(InformOfNoPatch);
		
		MainMenu()->GetGS()->m_pGS_Patching->CheckForPatch(InformOfNoPatch);
	}
};


class CCC_GSCDKey: public CCC_String{
public:
	CCC_GSCDKey(LPCSTR N, LPSTR V, int _size) : CCC_String(N, V, _size)  { bEmptyArgsHandled = false; };
	virtual void Execute(LPCSTR arguments)
	{
		CCC_String::Execute(arguments);	

		WriteRegistry_StrValue(REGISTRY_VALUE_GSCDKEY, value);

		if (g_pGamePersistent && MainMenu()) MainMenu()->ValidateCDKey();
	}
	virtual void	Save	(IWriter *F)	{};
};

// Speedrun Mod Commands

// ----------------- CCC_SRM wrapper classes (updated) -----------------
// Boolean wrappers for SRM toggles (7) - print status on empty args and save to user.ltx
class CCC_SRM_Speedometer : public CCC_Boolean {
public:
	CCC_SRM_Speedometer(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Average : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Average(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Horizontal : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Horizontal(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};


class CCC_SRM_Speedometer_Draw_Accel : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Accel(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Jerk : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Jerk(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Vertical : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Vertical(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Distance : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Distance(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Max : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Max(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Labels : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Labels(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

// One log line per landing with the speedometer's jmax and gap (Speedometer.cpp), for the tests.
// It is not saved: a test configuration that turns it on leaves nothing in user.ltx.
class CCC_SRM_Speedometer_Log : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Log(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { }
};

// The world's state per tick in the log (tas_editor/TasEdWorldLog.h), for the tests. Neither value is
// saved: a test configuration that turns them on leaves nothing in user.ltx.
class CCC_TasTestWorldLog : public CCC_Integer {
public:
	CCC_TasTestWorldLog(LPCSTR N, int* V, int _min, int _max) : CCC_Integer(N, V, _min, _max) { }
	virtual void Save(IWriter* F) { }
};

// tas_event_log (TasEventLog.h): the [tas_event] lines in all three worlds. A user cvar, never saved: a test that turns
// it on leaves nothing in user.ltx. Setting it also sets or clears the engine's per-tick hook (the cond line).
class CCC_TasEventLog : public CCC_Integer {
public:
	CCC_TasEventLog(LPCSTR N, int* V, int _min, int _max) : CCC_Integer(N, V, _min, _max) { }
	virtual void Execute(LPCSTR args) {
		CCC_Integer::Execute(args);
		if (SrmPureInUserScope()) return;		// the value is only kept
		TasEventSetLog(*value);
	}
	virtual void Save(IWriter* F) { }
};

// tas_test_nohit (registered only with -tas_test): CBulletManager::test_callback takes the vanilla "don't hit actor"
// branch for every bullet not fired by the actor, after its own random draw; never saved.
class CCC_TasTestNoHit : public CCC_Integer {
public:
	CCC_TasTestNoHit(LPCSTR N, int* V, int _min, int _max) : CCC_Integer(N, V, _min, _max) { }
	virtual void Save(IWriter* F) { }
};

// tas_test_shell_flag (registered only with -tas_test, 0..255): the start world reader writes the value into every
// auto-disable flag byte of its own copy of an asleep shell before it hashes S (tas_editor/TasEdStartWorld.h; plan
// 2026-12-05 section 10); never saved.
extern int g_tas_test_shell_flag;
class CCC_TasTestShellFlag : public CCC_Integer {
public:
	CCC_TasTestShellFlag(LPCSTR N, int* V, int _min, int _max) : CCC_Integer(N, V, _min, _max) { }
	virtual void Save(IWriter* F) { }
};

// tas_test_input (registered only with -tas_test): queues synthetic DirectInput records that CInput takes in its own
// device poll (TASTestTools.h).
//   tas_test_input <when> key <dik|keyname> down|up
//   tas_test_input <when> btn <0|1|2> down|up
//   tas_test_input <when> move <dx> <dy>
//   tas_test_input <when> wheel <d>
//   tas_test_input clear | dump
// <when>: now (the next poll), f<N> (the first poll N frames after this command), st<N> (the first poll while a program
// runs whose script tick is N or later).
class CCC_TasTestInput : public IConsole_Command {
public:
	CCC_TasTestInput(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; }
	virtual void Info(TInfo& I) { strcpy(I, "<now|f<N>|st<N>> key <dik|kNAME> down|up | btn <0..2> down|up | move <dx> <dy> | wheel <d>; or clear | dump"); }
	virtual void Save(IWriter* F) { }
	static bool parse_int(LPCSTR s, int& v) {
		if (!s || !*s) return false;
		char* end = 0;
		const long r = strtol(s, &end, 0);
		if (!end || *end) return false;
		v = int(r);
		return true;
	}
	static void dump() {
		string512 keys;	keys[0] = 0;
		for (int i = 0; i < CInput::COUNT_KB_BUTTONS && pInput; ++i)
			if (pInput->iGetAsyncKeyState(i)) {
				string16 one; sprintf_s(one, sizeof(one), "%s%d", keys[0] ? "," : "", i);
				if (xr_strlen(keys) + xr_strlen(one) + 1 < sizeof(keys)) strcat_s(keys, sizeof(keys), one);
			}
		int b[3] = {0, 0, 0};
		for (int i = 0; i < 3 && pInput; ++i) b[i] = pInput->iGetAsyncBtnState(i) ? 1 : 0;
		float x = 0.f, y = 0.f; int vis = 0;
		if (GetUICursor()) { Fvector2 p = GetUICursor()->GetPos(); x = p.x; y = p.y; vis = GetUICursor()->IsVisible() ? 1 : 0; }
		LPCSTR ir = "-";
		if (pInput && pInput->CurrentIR()) { ir = typeid(*pInput->CurrentIR()).name(); if (!strncmp(ir, "class ", 6)) ir += 6; }
		Msg("[tas_test] input dump keys=%s btn=%d%d%d cur=%.1f,%.1f vis=%d ir=%s pending=%u st=%d f=%u", keys[0] ? keys : "-", b[0], b[1], b[2], x, y,
			vis, ir, TASTestInputPending(), TasEventTick(), Device.dwFrame);
	}
	virtual void Execute(LPCSTR args) {
		string256 a[5];
		for (int i = 0; i < 5; ++i) a[i][0] = 0;
		const int n = args ? sscanf(args, "%255s %255s %255s %255s %255s", a[0], a[1], a[2], a[3], a[4]) : 0;
		if (n == 1 && !xr_strcmp(a[0], "clear")) { TASTestInputClear(); Msg("[tas_test] input clear pending=0"); return; }
		if (n == 1 && !xr_strcmp(a[0], "dump")) { dump(); return; }
		if (n < 2) { InvalidSyntax(); return; }
		int when = eTASTestInputNow; int v = 0; u32 value = 0;
		if (!xr_strcmp(a[0], "now"))										when = eTASTestInputNow;
		else if (a[0][0] == 'f' && parse_int(a[0] + 1, v) && v >= 0)		{ when = eTASTestInputFrame; value = Device.dwFrame + u32(v); }
		else if (a[0][0] == 's' && a[0][1] == 't' && parse_int(a[0] + 2, v) && v >= 0)	{ when = eTASTestInputScriptTick; value = u32(v); }
		else { InvalidSyntax(); return; }
		const bool down = n >= 4 && !xr_strcmp(a[3], "down");
		const bool up = n >= 4 && !xr_strcmp(a[3], "up");
		string128 what;
		if (!xr_strcmp(a[1], "key") && n == 4 && (down || up)) {
			int dik = -1;
			if (!parse_int(a[2], dik)) { _keyboard* k = keyname_to_ptr(a[2]); dik = k ? k->dik : -1; }
			if (dik <= 0 || dik >= CInput::COUNT_KB_BUTTONS) { Msg("! tas_test_input: '%s' is not a keyboard DIK code or key name", a[2]); return; }
			TASTestInputQueue(when, value, eTASTestInputKeyboard, u32(dik), down ? 0x80u : 0u);
			sprintf_s(what, sizeof(what), "key dik=%d %s", dik, down ? "down" : "up");
		} else if (!xr_strcmp(a[1], "btn") && n == 4 && (down || up) && parse_int(a[2], v) && v >= 0 && v <= 2) {
			TASTestInputQueue(when, value, eTASTestInputMouse, u32(DIMOFS_BUTTON0 + v), down ? 0x80u : 0u);
			sprintf_s(what, sizeof(what), "btn %d %s", v, down ? "down" : "up");
		} else if (!xr_strcmp(a[1], "move") && n == 4) {
			int dx = 0, dy = 0;
			if (!parse_int(a[2], dx) || !parse_int(a[3], dy)) { InvalidSyntax(); return; }
			if (dx) TASTestInputQueue(when, value, eTASTestInputMouse, DIMOFS_X, u32(dx));
			if (dy) TASTestInputQueue(when, value, eTASTestInputMouse, DIMOFS_Y, u32(dy));
			sprintf_s(what, sizeof(what), "move dx=%d dy=%d", dx, dy);
		} else if (!xr_strcmp(a[1], "wheel") && n == 3 && parse_int(a[2], v)) {
			TASTestInputQueue(when, value, eTASTestInputMouse, DIMOFS_Z, u32(v));
			sprintf_s(what, sizeof(what), "wheel z=%d", v);
		} else { InvalidSyntax(); return; }
		string32 at;
		if (when == eTASTestInputNow)			strcpy_s(at, sizeof(at), "now");
		else if (when == eTASTestInputFrame)	sprintf_s(at, sizeof(at), "f%u", value);
		else									sprintf_s(at, sizeof(at), "st%u", value);
		Msg("[tas_test] input queued %s when=%s pending=%u f=%u st=%d", what, at, TASTestInputPending(), Device.dwFrame, TasEventTick());
	}
};

class CCC_TasTestWorldObject : public IConsole_Command {
public:
	CCC_TasTestWorldObject(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; bLowerCaseArgs = FALSE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, g_tas_test_world_object[0] ? g_tas_test_world_object : "\"\""); return; }
		if (!xr_strcmp(args, "\"\"")) g_tas_test_world_object[0] = 0;
		else strncpy_s(g_tas_test_world_object, sizeof(g_tas_test_world_object), args, _TRUNCATE);
		Msg("%s = %s", cName, g_tas_test_world_object[0] ? g_tas_test_world_object : "\"\"");
	}
	virtual void Info(TInfo& I) { strcpy(I, "an object name, or \"\" for none"); }
	virtual void Save(IWriter* F) { }
};

// tas_strafebot_rearm: re-arms the strafebot for the current jump (StrafebotRearm), for a lift exit other than
// liftexit(), which re-arms by itself. No argument; nothing happens while tas_strafebot is off.
class CCC_TasStrafebotRearm : public IConsole_Command {
public:
	CCC_TasStrafebotRearm(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR) { StrafebotRearm(); }
	virtual void Info(TInfo& I) { strcpy(I, "no arguments"); }
	virtual void Save(IWriter* F) { }
};

class CCC_SRM_Cgaz : public CCC_Boolean {
public:
	CCC_SRM_Cgaz(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};


// The elevator zone highlight (spec 9): no argument prints the state; Save writes a line only while on.
class CCC_TAS_HighlightElevatorZone : public CCC_Boolean {
public:
	CCC_TAS_HighlightElevatorZone(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (args && *args) CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (F && *value) F->w_printf("%s 1\n", cName); }	// off: no line (the base class would write one)
};

class CCC_SRM_Speedometer_Draw_Jump_Max : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Jump_Max(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Jump_Gap : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Jump_Gap(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};

class CCC_SRM_Speedometer_Draw_Jump_Speed : public CCC_Boolean {
public:
	CCC_SRM_Speedometer_Draw_Jump_Speed(LPCSTR N, int* V, int _min = 0, int _max = 1)
		: CCC_Boolean(N, V, _min, _max) { bEmptyArgsHandled = TRUE; }
	virtual void Execute(LPCSTR args) {
		if (!args || !*args) { Msg("%s = %s", cName, (*value) ? "on" : "off"); return; }
		CCC_Boolean::Execute(args);
		Msg("%s = %s", cName, (*value) ? "on" : "off");
	}
	virtual void Save(IWriter* F) { if (!F) return; F->w_printf("%s %d\n", cName, *value); }
};


void CCC_RegisterCommands()
{
	// options
	g_OptConCom.Init();
	{ extern void SRMEdRegisterCommands(); SRMEdRegisterCommands(); } // srm demo editor commands

	CMD1(CCC_MemStats,			"stat_memory"			);
	// game
	psActorFlags.set(AF_ALWAYSRUN, true);
	CMD3(CCC_Mask,				"g_always_run",			&psActorFlags,	AF_ALWAYSRUN);
	CMD1(CCC_GameDifficulty,	"g_game_difficulty"		);
	CMD1(CCC_Restart,			"g_restart"				);

	CMD1(CCC_RestartFast,		"g_restart_fast"		);
#ifndef MASTER_GOLD
	CMD1(CCC_Money,				"g_money"				);
#endif // MASTER_GOLD

	CMD1(CCC_Kill,				"g_kill"				);
	CMD3(CCC_Mask,				"g_backrun",			&psActorFlags,	AF_RUN_BACKWARD);

	// alife
#ifdef DEBUG
	CMD1(CCC_ALifePath,			"al_path"				);		// build path
#endif // DEBUG
	CMD1(CCC_ALifeSave,			"save"					);		// save game
	CMD1(CCC_ALifeSave,			"quicksave"			);		// save to <username>_quicksave
	CMD1(CCC_ALifeLoadFrom,		"load"					);		// load game from ...
	CMD1(CCC_ALifeQuickLoad,	"quickload"			);		// load <username>_quicksave
	CMD1(CCC_ALifeQuickHardLoad,	"quickhardload"		);		// full load, then save and load <username>_quicksave before the actor's first update
	CMD1(CCC_FlushLog,			"flush"					);		// flush log
#ifndef MASTER_GOLD
	CMD1(CCC_ALifeTimeFactor,		"al_time_factor"		);		// set time factor
	CMD1(CCC_ALifeSwitchDistance,	"al_switch_distance"	);		// set switch distance
	CMD1(CCC_ALifeProcessTime,		"al_process_time"		);		// set process time
	CMD1(CCC_ALifeObjectsPerUpdate,	"al_objects_per_update"	);		// set process time
	CMD1(CCC_ALifeSwitchFactor,		"al_switch_factor"		);		// set switch factor
#endif // MASTER_GOLD
#ifndef MASTER_GOLD
	CMD3(CCC_Mask,				"hud_weapon",			&psHUD_Flags,	HUD_WEAPON);
	CMD3(CCC_Mask,				"hud_info",				&psHUD_Flags,	HUD_INFO);
	CMD3(CCC_Mask,				"hud_draw",				&psHUD_Flags,	HUD_DRAW);
	CMD3(CCC_Mask,				"hud_crosshair",		&psHUD_Flags,	HUD_CROSSHAIR);
	CMD3(CCC_Mask,				"hud_crosshair_dist",	&psHUD_Flags,	HUD_CROSSHAIR_DIST);
#endif // MASTER_GOLD
	// hud
	psHUD_Flags.set(HUD_CROSSHAIR,		true);
	psHUD_Flags.set(HUD_WEAPON,			true);
	psHUD_Flags.set(HUD_DRAW,			true);
	psHUD_Flags.set(HUD_INFO,			true);

	CMD3(CCC_Mask,				"hud_crosshair",		&psHUD_Flags,	HUD_CROSSHAIR);
	CMD3(CCC_Mask,				"hud_crosshair_dist",	&psHUD_Flags,	HUD_CROSSHAIR_DIST);

#ifdef DEBUG
	CMD2(CCC_Float,				"hud_fov",				&psHUD_FOV);
#endif // DEBUG

	// Demo
	CMD1(CCC_DemoPlay,			"demo_play"				);

#ifndef MASTER_GOLD
	CMD1(CCC_DemoRecord,		"demo_record"			);
	// ai
	CMD3(CCC_Mask,				"mt_ai_vision",			&g_mt_config,	mtAiVision);
	CMD3(CCC_Mask,				"mt_level_path",		&g_mt_config,	mtLevelPath);
	CMD3(CCC_Mask,				"mt_detail_path",		&g_mt_config,	mtDetailPath);
	CMD3(CCC_Mask,				"mt_object_handler",	&g_mt_config,	mtObjectHandler);
	CMD3(CCC_Mask,				"mt_sound_player",		&g_mt_config,	mtSoundPlayer);
	CMD3(CCC_Mask,				"mt_bullets",			&g_mt_config,	mtBullets);
	CMD3(CCC_Mask,				"mt_script_gc",			&g_mt_config,	mtLUA_GC);
	CMD3(CCC_Mask,				"mt_level_sounds",		&g_mt_config,	mtLevelSounds);
	CMD3(CCC_Mask,				"mt_alife",				&g_mt_config,	mtALife);
#endif // MASTER_GOLD

#ifdef DEBUG
	CMD4(CCC_Integer,			"lua_gcstep",			&psLUA_GCSTEP,	1, 1000);
	CMD3(CCC_Mask,				"ai_debug",				&psAI_Flags,	aiDebug);
	CMD3(CCC_Mask,				"ai_dbg_brain",			&psAI_Flags,	aiBrain);
	CMD3(CCC_Mask,				"ai_dbg_motion",		&psAI_Flags,	aiMotion);
	CMD3(CCC_Mask,				"ai_dbg_frustum",		&psAI_Flags,	aiFrustum);
	CMD3(CCC_Mask,				"ai_dbg_funcs",			&psAI_Flags,	aiFuncs);
	CMD3(CCC_Mask,				"ai_dbg_alife",			&psAI_Flags,	aiALife);
	CMD3(CCC_Mask,				"ai_dbg_lua",			&psAI_Flags,	aiLua);
	CMD3(CCC_Mask,				"ai_dbg_goap",			&psAI_Flags,	aiGOAP);
	CMD3(CCC_Mask,				"ai_dbg_goap_script",	&psAI_Flags,	aiGOAPScript);
	CMD3(CCC_Mask,				"ai_dbg_goap_object",	&psAI_Flags,	aiGOAPObject);
	CMD3(CCC_Mask,				"ai_dbg_cover",			&psAI_Flags,	aiCover);
	CMD3(CCC_Mask,				"ai_dbg_anim",			&psAI_Flags,	aiAnimation);
	CMD3(CCC_Mask,				"ai_dbg_vision",		&psAI_Flags,	aiVision);
	CMD3(CCC_Mask,				"ai_dbg_monster",		&psAI_Flags,	aiMonsterDebug);
	CMD3(CCC_Mask,				"ai_dbg_stalker",		&psAI_Flags,	aiStalker);
	CMD3(CCC_Mask,				"ai_stats",				&psAI_Flags,	aiStats);
	CMD3(CCC_Mask,				"ai_dbg_destroy",		&psAI_Flags,	aiDestroy);
	CMD3(CCC_Mask,				"ai_dbg_serialize",		&psAI_Flags,	aiSerialize);
	CMD3(CCC_Mask,				"ai_dbg_dialogs",		&psAI_Flags,	aiDialogs);
	CMD3(CCC_Mask,				"ai_dbg_infoportion",	&psAI_Flags,	aiInfoPortion);

	CMD3(CCC_Mask,				"ai_draw_game_graph",				&psAI_Flags,	aiDrawGameGraph				);
	CMD3(CCC_Mask,				"ai_draw_game_graph_stalkers",		&psAI_Flags,	aiDrawGameGraphStalkers		);
	CMD3(CCC_Mask,				"ai_draw_game_graph_objects",		&psAI_Flags,	aiDrawGameGraphObjects		);

	CMD3(CCC_Mask,				"ai_nil_object_access",	&psAI_Flags,	aiNilObjectAccess);

	CMD3(CCC_Mask,				"ai_draw_visibility_rays",	&psAI_Flags,	aiDrawVisibilityRays);
	CMD3(CCC_Mask,				"ai_animation_stats",		&psAI_Flags,	aiAnimationStats);

#ifdef DEBUG_MEMORY_MANAGER
	CMD3(CCC_Mask,				"debug_on_frame_gather_stats",				&psAI_Flags,	aiDebugOnFrameAllocs);
	CMD4(CCC_Float,				"debug_on_frame_gather_stats_frequency",	&debug_on_frame_gather_stats_frequency, 0.f, 1.f);
	CMD1(CCC_MemAllocShowStats,	"debug_on_frame_show_stats");
	CMD1(CCC_MemAllocClearStats,"debug_on_frame_clear_stats");
#endif // DEBUG_MEMORY_MANAGER

	CMD1(CCC_DumpModelBones,	"debug_dump_model_bones");

	CMD1(CCC_DrawGameGraphAll,		"ai_draw_game_graph_all");
	CMD1(CCC_DrawGameGraphCurrent,	"ai_draw_game_graph_current_level");
	CMD1(CCC_DrawGameGraphLevel,	"ai_draw_game_graph_level");

	CMD4(CCC_Integer,			"ai_dbg_inactive_time",	&g_AI_inactive_time, 0, 1000000);
	
	CMD1(CCC_DebugNode,			"ai_dbg_node");
	CMD1(CCC_ScriptDbg,			"script_debug_break");
	CMD1(CCC_ScriptDbg,			"script_debug_stop");
	CMD1(CCC_ScriptDbg,			"script_debug_restart");
	
	CMD1(CCC_ShowMonsterInfo,	"ai_monster_info");
	CMD1(CCC_DebugFonts,		"debug_fonts");
	CMD1(CCC_TuneAttachableItem,"dbg_adjust_attachable_item");

	// adjust mode support
	CMD4(CCC_Integer,			"hud_adjust_mode",		&g_bHudAdjustMode,	0, 5);
	CMD4(CCC_Float,				"hud_adjust_value",		&g_fHudAdjustValue,	0.0f, 1.0f);

	CMD1(CCC_ShowAnimationStats,"ai_show_animation_stats");
#endif // DEBUG
	
#ifndef MASTER_GOLD
	CMD3(CCC_Mask,				"ai_ignore_actor",		&psAI_Flags,	aiIgnoreActor);
#endif // MASTER_GOLD

	// Physics
	CMD1(CCC_PHFps,				"ph_frequency"																					);
	CMD1(CCC_PHIterations,		"ph_iterations"																					);

#ifdef DEBUG
	CMD1(CCC_PHGravity,			"ph_gravity"																					);
	CMD4(CCC_FloatBlock,		"ph_timefactor",				&phTimefactor				,			0.0001f	,1000.f			);
	CMD4(CCC_FloatBlock,		"ph_break_common_factor",		&phBreakCommonFactor		,			0.f		,1000000000.f	);
	CMD4(CCC_FloatBlock,		"ph_rigid_break_weapon_factor",	&phRigidBreakWeaponFactor	,			0.f		,1000000000.f	);
	CMD4(CCC_Integer,			"ph_tri_clear_disable_count",	&ph_tri_clear_disable_count	,			0,		255				);
	CMD4(CCC_FloatBlock,		"ph_tri_query_ex_aabb_rate",	&ph_tri_query_ex_aabb_rate	,			1.01f	,3.f			);
#endif // DEBUG

	//CMD4(CCC_FloatBlock,		"snd_collide_max_volume",		&collide_volume_max			,			1.f		,5000.f			);
	//CMD4(CCC_FloatBlock,		"snd_collide_min_volume",		&collide_volume_min 		,			0.f		,5000.f			);
	// Mad Max
	// Net Interpolation
	CMD4(CCC_Float,					"net_cl_interpolation",		&g_cl_lvInterp,				-1,1);
	CMD4(CCC_Integer,				"net_cl_icurvetype",		&g_cl_InterpolationType,	0, 2)	;
	CMD4(CCC_Integer,				"net_cl_icurvesize",		(int*)&g_cl_InterpolationMaxPoints,	0, 2000)	;
	
	CMD1(CCC_Net_CL_Resync,			"net_cl_resync" );
	CMD1(CCC_Net_CL_ClearStats,		"net_cl_clearstats" );
	CMD1(CCC_Net_SV_ClearStats,		"net_sv_clearstats" );
//	CMD4(CCC_Integer,				"net_cl_inputguaranteed",	&net_cl_inputguaranteed,	0, 1)	;
//	CMD4(CCC_Net_CL_InputUpdateRate,"net_cl_inputupdaterate",	&net_cl_inputupdaterate,	1, 100)	;

#ifndef MASTER_GOLD
	CMD1(CCC_JumpToLevel,	"jump_to_level"		);
	CMD3(CCC_Mask,			"g_god",			&psActorFlags,	AF_GODMODE	);
	CMD3(CCC_Mask,			"g_unlimitedammo",	&psActorFlags,	AF_UNLIMITEDAMMO);
	CMD1(CCC_Script,		"run_script");
	CMD1(CCC_ScriptCommand,	"run_string");
#endif // MASTER_GOLD

	CMD3(CCC_Mask,		"g_autopickup",			&psActorFlags,	AF_AUTOPICKUP);


	// Network
	CMD4(CCC_Integer,	"net_cl_update_rate",	&psNET_ClientUpdate,1,		100				);
	CMD4(CCC_Integer,	"net_cl_pending_lim",	&psNET_ClientPending,0,		10				);
	CMD4(CCC_Integer,	"net_sv_update_rate",	&psNET_ServerUpdate,1,		100				);
	CMD4(CCC_Integer,	"net_sv_pending_lim",	&psNET_ServerPending,0,		10				);
//	CMD3(CCC_String,	"net_name",				psNET_Name,			32						);
	CMD3(CCC_Mask,		"net_sv_log_data",		&psNET_Flags,		NETFLAG_LOG_SV_PACKETS	);
	CMD3(CCC_Mask,		"net_cl_log_data",		&psNET_Flags,		NETFLAG_LOG_CL_PACKETS	);
#ifdef DEBUG
	CMD3(CCC_Mask,		"net_dump_size",		&psNET_Flags,		NETFLAG_DBG_DUMPSIZE	);
	CMD1(CCC_Dbg_NumObjects,	"net_dbg_objects"				);
#endif // DEBUG
	CMD3(CCC_GSCDKey,	"cdkey",				gsCDKey,			sizeof(gsCDKey)			);

	CMD4(CCC_Integer,	"g_eventdelay",			&g_dwEventDelay,	0,	1000);

	CMD4(CCC_Integer,	"g_corpsenum",			(int*)&g_dwMaxCorpses,		0,	100);

#ifdef DEBUG
	CMD1(CCC_LuaHelp,				"lua_help");
	CMD1(CCC_ShowSmartCastStats,	"show_smart_cast_stats");
	CMD1(CCC_ClearSmartCastStats,	"clear_smart_cast_stats");

	CMD3(CCC_Mask,		"dbg_draw_actor_alive",		&dbg_net_Draw_Flags,	(1<<0));
	CMD3(CCC_Mask,		"dbg_draw_actor_dead",		&dbg_net_Draw_Flags,	(1<<1));
	CMD3(CCC_Mask,		"dbg_draw_customzone",		&dbg_net_Draw_Flags,	(1<<2));
	CMD3(CCC_Mask,		"dbg_draw_teamzone",		&dbg_net_Draw_Flags,	(1<<3));
	CMD3(CCC_Mask,		"dbg_draw_invitem",			&dbg_net_Draw_Flags,	(1<<4));
	CMD3(CCC_Mask,		"dbg_draw_actor_phys",		&dbg_net_Draw_Flags,	(1<<5));
	CMD3(CCC_Mask,		"dbg_draw_customdetector",	&dbg_net_Draw_Flags,	(1<<6));
	CMD3(CCC_Mask,		"dbg_destroy",				&dbg_net_Draw_Flags,	(1<<7));
	CMD3(CCC_Mask,		"dbg_draw_autopickupbox",	&dbg_net_Draw_Flags,	(1<<8));
	CMD3(CCC_Mask,		"dbg_draw_rp",				&dbg_net_Draw_Flags,	(1<<9));
	CMD3(CCC_Mask,		"dbg_draw_climbable",		&dbg_net_Draw_Flags,	(1<<10));
	CMD3(CCC_Mask,		"dbg_draw_skeleton",		&dbg_net_Draw_Flags,	(1<<11));


	CMD3(CCC_Mask,		"dbg_draw_ph_contacts",			&ph_dbg_draw_mask,	phDbgDrawContacts);
	CMD3(CCC_Mask,		"dbg_draw_ph_enabled_aabbs",	&ph_dbg_draw_mask,	phDbgDrawEnabledAABBS);
	CMD3(CCC_Mask,		"dbg_draw_ph_intersected_tries",&ph_dbg_draw_mask,	phDBgDrawIntersectedTries);
	CMD3(CCC_Mask,		"dbg_draw_ph_saved_tries",		&ph_dbg_draw_mask,	phDbgDrawSavedTries);
	CMD3(CCC_Mask,		"dbg_draw_ph_tri_trace",		&ph_dbg_draw_mask,	phDbgDrawTriTrace);
	CMD3(CCC_Mask,		"dbg_draw_ph_positive_tries",	&ph_dbg_draw_mask,	phDBgDrawPositiveTries);
	CMD3(CCC_Mask,		"dbg_draw_ph_negative_tries",	&ph_dbg_draw_mask,	phDBgDrawNegativeTries);
	CMD3(CCC_Mask,		"dbg_draw_ph_tri_test_aabb",	&ph_dbg_draw_mask,	phDbgDrawTriTestAABB);
	CMD3(CCC_Mask,		"dbg_draw_ph_tries_changes_sign",&ph_dbg_draw_mask,	phDBgDrawTriesChangesSign);
	CMD3(CCC_Mask,		"dbg_draw_ph_tri_point"			,&ph_dbg_draw_mask,	phDbgDrawTriPoint);
	CMD3(CCC_Mask,		"dbg_draw_ph_explosion_position",&ph_dbg_draw_mask,	phDbgDrawExplosionPos);
	CMD3(CCC_Mask,		"dbg_draw_ph_statistics"		,&ph_dbg_draw_mask,	phDbgDrawObjectStatistics);
	CMD3(CCC_Mask,		"dbg_draw_ph_mass_centres"		,&ph_dbg_draw_mask,	phDbgDrawMassCenters);
	CMD3(CCC_Mask,		"dbg_draw_ph_death_boxes"		,&ph_dbg_draw_mask,	phDbgDrawDeathActivationBox);
	CMD3(CCC_Mask,		"dbg_draw_ph_hit_app_pos"		,&ph_dbg_draw_mask,	phHitApplicationPoints);
	CMD3(CCC_Mask,		"dbg_draw_ph_cashed_tries_stats",&ph_dbg_draw_mask,	phDbgDrawCashedTriesStat);
	CMD3(CCC_Mask,		"dbg_draw_ph_car_dynamics"		,&ph_dbg_draw_mask,	phDbgDrawCarDynamics);
	CMD3(CCC_Mask,		"dbg_draw_ph_car_plots"			,&ph_dbg_draw_mask,	phDbgDrawCarPlots);
	CMD3(CCC_Mask,		"dbg_ph_ladder"					,&ph_dbg_draw_mask,	phDbgLadder);
	CMD3(CCC_Mask,		"dbg_draw_ph_explosions"		,&ph_dbg_draw_mask,	phDbgDrawExplosions);
	CMD3(CCC_Mask,		"dbg_draw_car_plots_all_trans"	,&ph_dbg_draw_mask,	phDbgDrawCarAllTrnsm);
	CMD3(CCC_Mask,		"dbg_draw_ph_zbuffer_disable"	,&ph_dbg_draw_mask,	phDbgDrawZDisable);
	CMD3(CCC_Mask,		"dbg_ph_obj_collision_damage"	,&ph_dbg_draw_mask,	phDbgDispObjCollisionDammage);
	CMD_RADIOGROUPMASK2("dbg_ph_ai_always_phmove",&ph_dbg_draw_mask,phDbgAlwaysUseAiPhMove,"dbg_ph_ai_never_phmove",&ph_dbg_draw_mask,phDbgNeverUseAiPhMove);
	CMD3(CCC_Mask,		"dbg_ph_ik_anim_goal_only"		,&ph_dbg_draw_mask,	phDbgIKAnimGoalOnly);
	CMD3(CCC_Mask,		"dbg_draw_ph_ik_goal"			,&ph_dbg_draw_mask,	phDbgDrawIKGoal);
	CMD3(CCC_Mask,		"dbg_ph_ik_limits"				,&ph_dbg_draw_mask,	phDbgIKLimits);
	CMD3(CCC_Mask,		"dbg_ph_character_control"		,&ph_dbg_draw_mask,	phDbgCharacterControl);
	CMD3(CCC_Mask,		"dbg_draw_ph_ray_motions"		,&ph_dbg_draw_mask,	phDbgDrawRayMotions);
	CMD4(CCC_Float,		"dbg_ph_vel_collid_damage_to_display",&dbg_vel_collid_damage_to_display,	0.f, 1000.f);
	CMD4(CCC_DbgBullets,"dbg_draw_bullet_hit",			&g_bDrawBulletHit,	0, 1)	;
	CMD1(CCC_DbgPhTrackObj,"dbg_track_obj");
	CMD3(CCC_Mask,		"dbg_ph_actor_restriction"		,&ph_dbg_draw_mask1,ph_m1_DbgActorRestriction);
#endif



#ifdef DEBUG
	CMD4(CCC_Integer,	"string_table_error_msg",	&CStringTable::m_bWriteErrorsToLog,	0,	1);

	CMD1(CCC_DumpInfos,				"dump_infos");
	CMD1(CCC_DumpMap,				"dump_map");
	CMD1(CCC_DumpCreatures,			"dump_creatures");

#endif

	CMD1(CCC_KickPlayer,	"sv_kick"					);		
	CMD1(CCC_BanPlayer,	"sv_banplayer"					);
	CMD1(CCC_ListPlayers,	"sv_listplayers"				);		
	
	CMD1(CCC_ChangeGameType,	"sv_changegametype"			);
	CMD1(CCC_ChangeLevel,		"sv_changelevel"				);
	CMD1(CCC_ChangeLevelGameType,		"sv_changelevelgametype"				);	

	CMD1(CCC_AddMap,		"sv_addmap"				);	
	CMD1(CCC_NextMap,		"sv_nextmap"				);	
	CMD1(CCC_PrevMap,		"sv_prevmap"				);
	CMD1(CCC_AnomalySet,	"sv_nextanomalyset"			);

	CMD1(CCC_Vote_Start,	"cl_votestart"				);
	CMD1(CCC_Vote_Stop,		"sv_votestop"				);
	CMD1(CCC_Vote_Yes,		"cl_voteyes"				);
	CMD1(CCC_Vote_No,		"cl_voteno"				);

#ifdef DEBUG
	CMD4(CCC_Integer,		"cl_calculateping",		&g_bCalculatePing,	0, 1)	;
	CMD4(CCC_Integer,		"dbg_show_ani_info",	&g_ShowAnimationInfo,	0, 1)	;
#endif // DEBUG

	CMD3(CCC_Mask,			"cl_dynamiccrosshair",	&psHUD_Flags,	HUD_CROSSHAIR_DYNAMIC);

	CMD1(CCC_MainMenu,		"main_menu"				);

#ifndef MASTER_GOLD
	CMD1(CCC_StartTimeSingle,	"start_time_single");
	CMD4(CCC_TimeFactorSingle,	"time_factor_single", &g_fTimeFactor, 0.f,flt_max);
#endif // MASTER_GOLD

	CMD1(CCC_StartTimeEnvironment,	"sv_setenvtime");

	CMD1(CCC_SetWeather,	"sv_setweather"			);

	CMD4(CCC_Integer,		"cl_cod_pickup_mode",	&g_b_COD_PickUpMode,	0, 1)	;

	CMD4(CCC_Integer,		"sv_remove_weapon",		&g_iWeaponRemove, -1, 1);
	CMD4(CCC_Integer,		"sv_remove_corpse",		&g_iCorpseRemove, -1, 1);
//	CMD4(CCC_Integer,		"cl_show_names",		&g_bShowPlayerNames, 0, 1);

	CMD4(CCC_Integer,		"sv_statistic_collect", &g_bCollectStatisticData, 0, 1);
	CMD1(CCC_SaveStatistic,	"sv_statistic_save");
	CMD4(CCC_Integer,		"sv_statistic_save_auto", &g_bStatisticSaveAuto, 0, 1);
#ifndef MASTER_GOLD
	CMD4(CCC_AuthCheck,		"sv_no_auth_check",		&g_SV_Disable_Auth_Check, 0, 1);
#endif // MASTER_GOLD

	CMD1(CCC_Name,			"name");
	
#ifdef DEBUG
	CMD4(CCC_Integer,		"dbg_dump_physics_step", &g_bDebugDumpPhysicsStep, 0, 1);

	extern	INT	g_Dump_Update_Write;
	extern	INT	g_Dump_Update_Read;
	CMD4(CCC_Integer,	"net_dbg_dump_update_write",	&g_Dump_Update_Write, 0, 1);
	CMD4(CCC_Integer,	"net_dbg_dump_update_read",	&g_Dump_Update_Read, 0, 1);

	CMD4(CCC_Integer,	"sv_artefact_spawn_force",		&g_SV_Force_Artefact_Spawn, 0, 1);
#endif

	CMD1(CCC_ReturnToBase,	"sv_return_to_base");
	CMD1(CCC_GetServerAddress,	"get_server_address");		

#ifdef DEBUG
	CMD4(CCC_Integer,	"cl_leave_tdemo",		&g_bLeaveTDemo, 0, 1);

	extern	INT	g_sv_Skip_Winner_Waiting;
	CMD4(CCC_Integer,	"sv_skip_winner_waiting",		&g_sv_Skip_Winner_Waiting, 0, 1);

	extern	INT g_sv_Wait_For_Players_Ready;
	CMD4(CCC_Integer,	"sv_wait_for_players_ready",	&g_sv_Wait_For_Players_Ready, 0, 1);

	CMD1(CCC_StartTeamMoney,	"sv_startteammoney"		);		
		
#endif
	extern	INT G_DELAYED_ROUND_TIME;	
	CMD4(CCC_Integer,	"sv_hail_to_winner_time",		&G_DELAYED_ROUND_TIME, 0, 60000);

	extern INT	g_sv_Pending_Wait_Time;
	CMD4(CCC_Integer,	"sv_pending_wait_time",		&g_sv_Pending_Wait_Time, 0, 60000);

	extern INT	g_sv_Client_Reconnect_Time;
	CMD4(CCC_Integer,	"sv_client_reconnect_time",		&g_sv_Client_Reconnect_Time, 0, 60);

	g_uCommonFlags.zero();
	g_uCommonFlags.set(flAiUseTorchDynamicLights, TRUE);

	CMD3(CCC_Mask,		"ai_use_torch_dynamic_lights",	&g_uCommonFlags, flAiUseTorchDynamicLights);

	CMD1(CCC_SwapTeams,	"g_swapteams"				);
#ifdef DEBUG
	CMD4(CCC_Integer,	"show_wnd_rect",				&g_show_wnd_rect, 0, 1);
	CMD4(CCC_Integer,	"show_wnd_rect_all",			&g_show_wnd_rect2, 0, 1);
	CMD1(CCC_Crash,		"crash"						);
#endif // DEBUG
	//-------------------------------------------------------------------------------------------------
	CMD4(CCC_SV_Integer,"sv_rpoint_freeze_time", (int*)&g_sv_base_dwRPointFreezeTime, 0, 60000);
	CMD4(CCC_SV_Integer,"sv_vote_enabled", (int*)&g_sv_base_bVotingEnabled, 0, 1);

	CMD4(CCC_SV_Integer,"sv_spectr_freefly"			,	(int*)&g_sv_mp_bSpectator_FreeFly	, 0, 1);
	CMD4(CCC_SV_Integer,"sv_spectr_firsteye"		,	(int*)&g_sv_mp_bSpectator_FirstEye	, 0, 1);
	CMD4(CCC_SV_Integer,"sv_spectr_lookat"			,	(int*)&g_sv_mp_bSpectator_LookAt	, 0, 1);
	CMD4(CCC_SV_Integer,"sv_spectr_freelook"		,	(int*)&g_sv_mp_bSpectator_FreeLook	, 0, 1);
	CMD4(CCC_SV_Integer,"sv_spectr_teamcamera"		,	(int*)&g_sv_mp_bSpectator_TeamCamera, 0, 1);	
	
	CMD4(CCC_SV_Integer,"sv_vote_participants"		,	(int*)&g_sv_mp_bCountParticipants	,	0,	1);	
	CMD4(CCC_SV_Float,	"sv_vote_quota"				,	&g_sv_mp_fVoteQuota					, 0.0f,1.0f);
	CMD4(CCC_SV_Float,	"sv_vote_time"				,	&g_sv_mp_fVoteTime					, 0.5f,10.0f);

	CMD4(CCC_SV_Integer,"sv_forcerespawn"			,	(int*)&g_sv_dm_dwForceRespawn		,	0,3600);	//sec
	CMD4(CCC_SV_Integer,"sv_fraglimit"				,	&g_sv_dm_dwFragLimit				,	0,100);
	CMD4(CCC_SV_Integer,"sv_timelimit"				,	&g_sv_dm_dwTimeLimit				,	0,180);		//min
	CMD4(CCC_SV_Integer,"sv_dmgblockindicator"		,	(int*)&g_sv_dm_bDamageBlockIndicators,	0, 1);
	CMD4(CCC_SV_Integer,"sv_dmgblocktime"			,	(int*)&g_sv_dm_dwDamageBlockTime	,	0, 600);	//sec
	CMD4(CCC_SV_Integer,"sv_anomalies_enabled"		,	(int*)&g_sv_dm_bAnomaliesEnabled	,	0, 1);
	CMD4(CCC_SV_Integer,"sv_anomalies_length"		,	(int*)&g_sv_dm_dwAnomalySetLengthTime,	0, 180); //min
	CMD4(CCC_SV_Integer,"sv_pda_hunt"				,	(int*)&g_sv_dm_bPDAHunt				,	0, 1);
	CMD4(CCC_SV_Integer,"sv_warm_up"				,	(int*)&g_sv_dm_dwWarmUp_MaxTime		,	0, 3600); //sec

#ifndef NDEBUG
	CMD4(CCC_SV_Integer,"sv_ignore_money_on_buy"	,	(int*)&g_sv_dm_bDMIgnore_Money_OnBuy,	0, 1);
#endif	

	CMD4(CCC_SV_Integer,"sv_auto_team_balance"		,	(int*)&g_sv_tdm_bAutoTeamBalance	,	0,1);
	CMD4(CCC_SV_Integer,"sv_auto_team_swap"			,	(int*)&g_sv_tdm_bAutoTeamSwap		,	0,1);
	CMD4(CCC_SV_Integer,"sv_friendly_indicators"	,	(int*)&g_sv_tdm_bFriendlyIndicators	,	0,1);
	CMD4(CCC_SV_Integer,"sv_friendly_names"			,	(int*)&g_sv_tdm_bFriendlyNames		,	0,1);
	CMD4(CCC_SV_Float,	"sv_friendlyfire"			,	&g_sv_tdm_fFriendlyFireModifier		,	0.0f,2.0f);

	CMD4(CCC_SV_Integer,"sv_artefact_respawn_delta"	,	(int*)&g_sv_ah_dwArtefactRespawnDelta	,0,600);	//sec
	CMD4(CCC_SV_Integer,"sv_artefacts_count"		,	(int*)&g_sv_ah_dwArtefactsNum			, 1,100);
	CMD4(CCC_SV_Integer,"sv_artefact_stay_time"		,	(int*)&g_sv_ah_dwArtefactStayTime		, 0,180);	//min
	CMD4(CCC_SV_Integer,"sv_reinforcement_time"		,	(int*)&g_sv_ah_iReinforcementTime		, -1,3600); //sec
	CMD4(CCC_SV_Integer,"sv_bearercantsprint"		,	(int*)&g_sv_ah_bBearerCantSprint				, 0, 1)	;
	CMD4(CCC_SV_Integer,"sv_shieldedbases"			,	(int*)&g_sv_ah_bShildedBases					, 0, 1)	;
	CMD4(CCC_SV_Integer,"sv_returnplayers"			,	(int*)&g_sv_ah_bAfReturnPlayersToBases		, 0, 1)	;


#ifndef MASTER_GOLD
	CMD4(CCC_Vector3,		"psp_cam_offset",				&CCameraLook2::m_cam_offset, Fvector().set(-1000,-1000,-1000),Fvector().set(1000,1000,1000));
#endif // MASTER_GOLD

#ifdef DEBUG
	extern	u32	g_dwDemoDeltaFrame;
	CMD4(CCC_SV_Integer,"demo_delta_frame"	,	(int*)&g_dwDemoDeltaFrame	,	0,100);
	CMD1(CCC_DumpObjects,							"dump_all_objects");
#endif // DEBUG

	CMD1(CCC_GSCheckForUpdates, "check_for_updates");
	
	// Speedrun Mod Commands
	
	CMD4(CCC_SRM_Speedometer,                 "srm_speedometer",                        &g_srm_speedometer,                      0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Average,    "srm_speedometer_draw_average",           &g_srm_speedometer_draw_average,         0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Horizontal, "srm_speedometer_draw_horizontal",        &g_srm_speedometer_draw_horizontal,      0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Accel,	  "srm_speedometer_draw_accel",		    &g_srm_speedometer_draw_accel,	     0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Jerk,	  "srm_speedometer_draw_jerk",		    &g_srm_speedometer_draw_jerk,	     0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Vertical,   "srm_speedometer_draw_vertical",          &g_srm_speedometer_draw_vertical,        0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Distance,   "srm_speedometer_draw_distance",          &g_srm_speedometer_draw_distance,        0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Max,        "srm_speedometer_draw_max",               &g_srm_speedometer_draw_max,             0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Jump_Max,   "srm_speedometer_draw_jump_max",          &g_srm_speedometer_draw_jump_max,        0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Jump_Gap,   "srm_speedometer_draw_jump_gap",          &g_srm_speedometer_draw_jump_gap,        0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Jump_Speed, "srm_speedometer_draw_jump_speed",        &g_srm_speedometer_draw_jump_speed,      0, 1);
	CMD4(CCC_SRM_Speedometer_Draw_Labels,     "srm_speedometer_draw_labels",            &g_srm_speedometer_draw_labels,          0, 1);
	CMD4(CCC_SRM_Speedometer_Log,             "srm_speedometer_log",                    &g_srm_speedometer_log,                  0, 1);
	CMD4(CCC_TasTestWorldLog, "tas_test_world_log", &g_tas_test_world_log, 0, 2);
	CMD4(CCC_TasEventLog, "tas_event_log", &g_tas_event_log, 0, 1);
	// The harness test tools exist only in a game started with -tas_test (TASTestTools.h).
	if (TASTestFlag()) {
		CMD4(CCC_TasTestNoHit, "tas_test_nohit", &g_tas_test_nohit, 0, 1);
		CMD4(CCC_TasTestShellFlag, "tas_test_shell_flag", &g_tas_test_shell_flag, 0, 255);
		CMD1(CCC_TasTestInput, "tas_test_input");
	}
	CMD1(CCC_TasTestWorldObject, "tas_test_world_object");
	
	CMD4(CCC_Integer,    "srm_speedometer_x",    &g_srm_speedometer_x,    0, 9999);
	CMD4(CCC_Integer,    "srm_speedometer_y",    &g_srm_speedometer_y,    0, 9999);
	CMD4(CCC_Float, "srm_speedometer_size", &g_srm_speedometer_size, 0.0f, 100.0f);
	CMD4(CCC_Boolean,   "srm_show_position",   &g_srm_show_position,   0, 1);
	CMD4(CCC_TASLockstep, "tas_lockstep",         &g_tas_lockstep,          0, 4);
	CMD4(CCC_Boolean,   "tas_lockstep_realtime", &g_tas_lockstep_realtime, 0, 1);
	CMD4(CCC_Boolean,   "tas_lockstep_auto",     &g_tas_lockstep_auto,     0, 1);
	CMD4(CCC_Boolean,   "tas_stamina_mapswitch", &g_tas_stamina_mapswitch, 0, 1);
	// tas_stamina_art_regen_true: belt artefacts restore at their full rate at any frame rate or lockstep tick (TASArtRegen.h).
	// 0: the vanilla belt clock.
	CMD4(CCC_Boolean,   "tas_stamina_art_regen_true", &g_tas_stamina_art_regen_true, 0, 1);
	// tas_zone_crows: in lockstep the anomaly zones are updated as vanilla crow mode would update them (xr_object.h).
	// 0: every tick, the legacy lockstep behaviour.
	CMD4(CCC_Boolean,   "tas_zone_crows",        &g_tas_zone_crows,        0, 1);
	// tas_radar_exo_loot: a fixed loot set on the Radar exoskeleton corpse, applied at its next online or load.
	// 0: the vanilla random loot.
	CMD4(CCC_Boolean,   "tas_radar_exo_loot",    &g_tas_radar_exo_loot,    0, 1);
	// tas_grenade_stable: the actor's own blast on the actor is deterministic (the steepest direction and the strongest push), so the editor predicts it
	// exactly (Explosive.cpp, design 2026-12-09-tas-grenade-stable). 0: the vanilla random blast. Set it in the console, not in a script.
	CMD4(CCC_Boolean,   "tas_grenade_stable",    &g_tas_grenade_stable,    0, 1);
	// tas_ignore_item_collision: items the actor drops while it is 1 do not collide with the actor until taken again.
	// 0: vanilla collision (gunjump). Not saved.
	CMD4(CCC_TAS_Ignore_Item_Collision, "tas_ignore_item_collision", &g_tas_ignore_item_collision, 0, 1);
	// tas_ghost_bullets: bullets of other senders that would hit the actor pass through as a vanilla miss.
	// 0: vanilla hits. Not saved.
	CMD4(CCC_TAS_Ghost_Bullets, "tas_ghost_bullets", &g_tas_ghost_bullets, 0, 1);
	CMD4(CCC_Boolean,   "tas_block_real_input",  &g_tas_block_real_input_cfg, 0, 1);
	CMD4(CCC_Integer,   "srm_show_position_x", &g_srm_show_position_x, 0, 9999);
	CMD4(CCC_Integer,   "srm_show_position_y", &g_srm_show_position_y, 0, 9999);
	CMD4(CCC_Float,     "srm_show_position_size", &g_srm_show_position_size, 0.0f, 100.0f);
	
	CMD4(CCC_Boolean,   "srm_timer",		   &g_srm_timer,		    0, 1);
	CMD4(CCC_Boolean,   "srm_timer_draw_run_time",     &g_srm_timer_draw_run_time,      0, 1);
	CMD4(CCC_Boolean,   "srm_timer_draw_map_time",     &g_srm_timer_draw_map_time,      0, 1); // formaly known as: segment_time: 		ON;
	CMD4(CCC_Boolean,   "srm_timer_draw_real_time",    &g_srm_timer_draw_real_time,     0, 1);
	CMD4(CCC_Boolean,   "srm_timer_draw_splits",	   &g_srm_timer_draw_splits,        0, 1); // formaly known as: show_splits: ON;
	CMD4(CCC_Boolean,   "srm_timer_splits_absolute",   &g_srm_timer_splits_absolute,    0, 1); // formaly known as: splits_total: ON;
	
	CMD4(CCC_Float,     "srm_timer_size",		   &g_srm_timer_size,  0.0f, 100.0f);
	
	CMD4(CCC_Integer,   "srm_timer_x",		   &g_srm_timer_x,       0, 9999);
	CMD4(CCC_Integer,   "srm_timer_y",		   &g_srm_timer_y,	 0, 9999);
	CMD4(CCC_Integer,   "srm_timer_precision",	   &g_srm_timer_precision,  0, 4); // formaly known as: two_decimal_points: ON; new version is supposed to go up to 4 decimal points of precision
	CMD4(CCC_Integer,   "srm_timer_stutter_threshold_ms", &g_srm_timer_stutter_threshold_ms, 0, 10000);
	
	
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_heading_color",     &g_srm_timer_heading_color,      0, 0xFFFFFF);
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_run_idle_color",    &g_srm_timer_run_idle_color,     0, 0xFFFFFF); // formaly known as: total_timer_idle_color: 	#006400;
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_run_active_color",  &g_srm_timer_run_active_color,   0, 0xFFFFFF); // formaly known as: total_timer_active_color: 	#39FF14
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_map_idle_color",    &g_srm_timer_map_idle_color,     0, 0xFFFFFF); // formaly known as: segment_timer_idle_color: 	#4169E1
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_map_active_color",  &g_srm_timer_map_active_color,   0, 0xFFFFFF); // formaly known as: segment_timer_active_color: 	#00BFFF
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_real_idle_color",   &g_srm_timer_real_idle_color,    0, 0xFFFFFF);
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_real_active_color", &g_srm_timer_real_active_color,  0, 0xFFFFFF);
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_splits_maps_color", &g_srm_timer_splits_maps_color,  0, 0xFFFFFF);	
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_splits_times_color",&g_srm_timer_splits_times_color, 0, 0xFFFFFF);
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_total_color",       &g_srm_timer_total_color, 	    0, 0xFFFFFF);
	CMD4(CCC_SRM_Timer_Color,   "srm_timer_total_time_color",  &g_srm_timer_total_time_color,   0, 0xFFFFFF);
	CMD2(CCC_SRM_Timer_Action, "timer_start_split", CCC_SRM_Timer_Action::eStartSplit);
	CMD2(CCC_SRM_Timer_Action, "timer_reset",       CCC_SRM_Timer_Action::eReset);
	CMD2(CCC_SRM_Timer_Action, "timer_skip",        CCC_SRM_Timer_Action::eSkip);
	CMD2(CCC_SRM_Timer_Action, "timer_undo",        CCC_SRM_Timer_Action::eUndo);
	CMD2(CCC_SRM_Timer_Action, "srm_timer_reload",  CCC_SRM_Timer_Action::eReload);
	CMD1(CCC_SRM_Timer_Dump,   "srm_timer_dump");
	CMD4(CCC_SRM_Timer_Log,    "srm_timer_log",     &g_srm_timer_log, 0, 1);
	CMD4(CCC_Boolean,   "srm_load_redraw",            &g_srm_load_redraw,                0, 1);
	CMD4(CCC_SRM_Load_Redraw_Interval,   "srm_load_redraw_interval_ms", &g_load_pump_interval_ms,              0, 1000);
	CMD4(CCC_Boolean,   "tas_replayer",                   &g_tas_replayer,                   0, 1);
	CMD4(CCC_Boolean,   "tas_replayer_level_scripts",     &g_tas_replayer_level_scripts,     0, 1);
	CMD4(CCC_Boolean,   "tas_replayer_saveloaded_default",&g_tas_replayer_saveloaded_default,0, 1);
	CMD4(CCC_Boolean,   "tas_replayer_level_scripts_early",&g_tas_replayer_level_scripts_early,0, 1);
	CMD4(CCC_Boolean,   "tas_replayer_startcheck",        &g_tas_replayer_startcheck,        0, 1);	// plan 2026-12-03-tas-loot-live-vs-true, W2 (default 1)
	CMD4(CCC_Boolean,   "tas_hardreload_entry_poses",     &g_tas_hardreload_entry_poses,     0, 1);	// plan 2026-12-05 level_hardreload keeps the entry save's poses, 3.1 (default 1; 0 = the in-place reload saves the poses of its tick)
	CMD4(CCC_Boolean,   "tas_replayer_runcheck",          &g_tas_replayer_runcheck,          0, 1);	// plan 2026-12-03-tas-loot-live-vs-true, R (default 1)
	CMD4(CCC_Boolean,   "tas_replayer_ui_isolation",      &g_tas_replayer_ui_isolation,      0, 1);	// plan 2026-12-03-tas-loot-live-vs-true, D2-D4 (default 0, user decision U1)
	CMD4(CCC_SRM_Timer_Color,   "tas_marker_color",       &g_tas_marker_color,              0, 0xFFFFFF);
	CMD4(CCC_SRM_Timer_Color,   "tas_marker_trail_color", &g_tas_marker_trail_color,        0, 0xFFFFFF);
	CMD1(CCC_TAS_Replayer_Reload, "tas_replayer_reload");
	CMD1(CCC_TAS_Replayer_Dump,   "tas_replayer_dump");
	CMD1(CCC_TAS_Replayer_List,   "tas_replayer_list");
	CMD1(CCC_TAS_Replayer_Selftest, "tas_replayer_selftest");
	CMD1(CCC_TAS_Replayer_Run,    "tas_replayer_run");
	CMD1(CCC_TAS_Replayer_Exec,   "tas_replayer_exec");
	CMD1(CCC_TAS_Autotest,        "tas_autotest");
	CMD1(CCC_TAS_EditorDev,       "tas_editor_dev");
	CMD4(CCC_Integer,   "tas_run_inactive",               &g_tas_run_inactive,               0, 1);
	CMD1(CCC_TAS_Replayer_Stop,   "tas_replayer_stop");
	CMD1(CCC_TAS_Trace_Begin,     "tas_trace");
	CMD1(CCC_TAS_Trace_Stop,      "tas_trace_stop");
	CMD1(CCC_TAS_Marker_Point,    "tas_marker_point");
	CMD1(CCC_TAS_Marker_Zone,     "tas_marker_zone");
	CMD1(CCC_TAS_Marker_Point_Change, "tas_marker_point_change");
	CMD1(CCC_TAS_Marker_Zone_Change,  "tas_marker_zone_change");
	CMD1(CCC_TAS_Marker_List,     "tas_marker_list");
	CMD1(CCC_TAS_Marker_Remove,   "tas_marker_remove");
	CMD1(CCC_TAS_Marker_Remove_All, "tas_marker_remove_all");
	CMD1(CCC_TAS_Trail_Start,     "+trail");
	CMD1(CCC_TAS_Trail_Stop,      "-trail");
	
	CMD4(CCC_SRM_Cgaz, "tas_cgaz",		 &g_tas_cgaz ,			 0, 1);
	CMD4(CCC_Float,    "tas_cgaz_length",    &g_tas_cgaz_length,    0.1f,  100.0f);
	CMD4(CCC_Float,    "tas_cgaz_threshold", &g_tas_cgaz_threshold, 0.0f,  100.0f);
	CMD4(CCC_Float,    "tas_cgaz_width",     &g_tas_cgaz_width,     0.001f, 10.0f);
	CMD4(CCC_TAS_HighlightElevatorZone, "tas_highlight_elevator_zone", &g_tas_highlight_elevator_zone, 0, 1);
	
	CMD4(CCC_Boolean,   "tas_strafebot",     &g_tas_strafebot,     0, 1);
	CMD4(CCC_Integer,   "tas_strafebot_side",        &g_tas_strafebot_side,        0, 2);
	CMD4(CCC_Float,     "tas_strafebot_kick_margin", &g_tas_strafebot_kick_margin, 0.0f, 0.1f);
	CMD4(CCC_Float,     "tas_strafebot_band_margin", &g_tas_strafebot_band_margin, 0.0f, 0.05f);
	CMD4(CCC_Boolean,   "tas_strafebot_nofrontback", &g_tas_strafebot_nofrontback, 0, 1);
	CMD4(CCC_Boolean,   "tas_strafebot_log",         &g_tas_strafebot_log,         0, 1);
	CMD4(CCC_Boolean,   "tas_strafebot_debug",       &g_tas_strafebot_debug,       0, 1);
	CMD4(CCC_Boolean,   "tas_strafebot_smoothcam",   &g_tas_strafebot_smoothcam,   0, 1);
	SRMDemoViewTurnSource(&g_tas_strafebot_smoothcam);	// srm demos: the first person view of a demo follows it (E.6a CAM TURN)
	CMD4(CCC_Integer,   "tas_strafebot_smoothcam_fadetime", &g_tas_strafebot_smoothcam_fadetime, 0, 10000);
	CMD1(CCC_TasStrafebotRearm, "tas_strafebot_rearm");
	
	// The editor session (tas_editor/TasEdConsole.cpp).
	TasEdRegisterConsoleCommands();

	// srm_pure: after the wrappers above, a row points at the command that is in the map.
	{ extern void SrmPureStockRegister(); SrmPureStockRegister(); }
	{ extern void TasPureRegister(); TasPureRegister(); }
}
