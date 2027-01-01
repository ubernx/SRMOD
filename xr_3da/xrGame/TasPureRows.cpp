// What srm_pure (SrmPure.h) does with the TAS tools: the settings that are off at 1, the refused actions, what else can be
// in effect, and what a switch ends or leaves behind.

#include "stdafx.h"
#include "../SrmPure.h"
#include "../TASReplayer.h"
#include "../Strafebot.h"
#include "../TASLockstep.h"
#include "../TASLoadClock.h"
#include "../TASLevelReload.h"
#include "../TASTrace.h"
#include "../TASTestTools.h"
#include "../TASEditorHost.h"
#include "../IGame_Level.h"
#include "../srm_demo/SRMDemoFacts.h"
#include "../xr_object.h"
#include "TasEventLog.h"
#include "tas_editor/TasEdWorldLog.h"
#include "tas_editor/TasEdBrowser.h"
#include "tas_editor/TasTestDriver.h"
#include "random32.h"
#include "sound_collection_storage.h"

bool TasEdSessionExists();					// a session or a start-state job

// console_commands.cpp
extern BOOL		g_srm_show_position;
extern int		g_srm_timer_stutter_threshold_ms;
extern BOOL		g_tas_cgaz;
extern BOOL		g_tas_highlight_elevator_zone;
extern BOOL		g_tas_strafebot;
extern int		g_tas_strafebot_side;
extern float	g_tas_strafebot_kick_margin;
extern float	g_tas_strafebot_band_margin;
extern BOOL		g_tas_strafebot_log;
extern BOOL		g_tas_strafebot_debug;
extern BOOL		g_tas_strafebot_nofrontback;
extern BOOL		g_tas_stamina_mapswitch;
extern BOOL		g_tas_stamina_art_regen_true;
extern BOOL		g_tas_radar_exo_loot;
extern BOOL		g_tas_grenade_stable;
extern BOOL		g_tas_ignore_item_collision;
extern BOOL		g_tas_ghost_bullets;
extern int		g_tas_ignore_actor_stamped;			// inventory_item.cpp

namespace
{
	void lockstep_changed()			{ if (g_pGameLevel)	g_pGameLevel->tas_reset_physics_phase(); }
	void event_log_changed()		{ TasEventSetLog(g_tas_event_log); }

	void row(LPCSTR name, void* var, u32 flags = 0, void (*changed)() = NULL, u32 pure_word = 0)
	{
		SSrmPureRow r				= { name, var, pure_word, NULL, flags, changed };
		SrmPureAddRow				(r);
	}

	// As x_ray.cpp and HW.cpp look for it, so "-tas_backgroundx" counts too. -tas_test and -srm_test are asked where they act.
	bool background_switch()		{ return strstr(Core.Params, "-tas_background") != NULL; }

	// What else can be in effect. At 1 the switch and the gates have ended all but the command line switches
	// and a test file, which needs -tas_test there.
	BOOL script_active(char*, u32)	{ return TASReplayerIsRunning(); }
	BOOL markers_active(char*, u32)	{ return !SrmPureOn() && TASReplayerMarkersDrawn(); }
	BOOL trace_active(char*, u32)	{ return !SrmPureOn() && (TASTraceArmed() || TASTraceActive()); }
	BOOL stamp_active(char*, u32)	{ return !SrmPureOn() && g_tas_ignore_actor_stamped > 0; }
	BOOL test_file_active(char*, u32)	{ return TasTestDriverActive(); }
	BOOL test_active(char*, u32)	{ return TASTestFlag(); }
	// Also at 1: what a load with the replayer on has seeded stays in the objects of the AI until the next load.
	BOOL seeds_active(char*, u32)	{ return g_pGameLevel && !TASSolverSeeded() && TASLoadClockSeedsInLevel(); }
	BOOL background_active(char*, u32)
	{
		static const bool present	= background_switch();
		return present;
	}

	LPCSTR refuse()
	{
		if (g_tas_editor_session || TasEdSessionExists())
			return "an editor session or a start-state job is open; tas_editor_close ends a session";
		if (tased::BrowserIsOpen())
			return "the TAS browser is open";
		if (g_tas_hard_reload_busy)
			return "a hard reload runs";
		// Its directives move the actor and do not pass the console.
		if (TasTestDriverActive() && !TASTestFlag())
			return "a test file runs";
		return NULL;
	}

	void before()
	{
		TASReplayerGiveBack			();
	}

	void after(BOOL on)
	{
		if (on)	StrafebotSmoothCamReset	();		// the view of a steered jump is held for the fade time
	}
}

// CPHWorld::Step chooses the order; the seeds are those of TASLoadClockSeedsActive, which also notes their use. An editor session
// seeds ::Random by itself while its world is frozen (CSession::SimRandomSeed), whatever the replayer says.
void TasRandomWords(char solver[64], char seeds[128])
{
	strcpy_s					(solver, 64, TASSolverSeeded() ? "seeded with the number of the step" : "stock, drawn from rand()");
	LPCSTR text					= "stock";
	if (g_tas_editor_session)
		text					= "repeated by an editor session";
	else if (g_tas_replayer)
		text					= "repeated at every load and tick";
	else if (TASLoadClockSeedsUsed())
		text					= TASSolverSeeded() ? "stock; repeated ones were in use before"
			: TASLoadClockSeedsInLevel() ? "stock, seeded anew after a replay; those of the AI repeat until the next load"
			: "stock, seeded anew after a replay";
	strcpy_s					(seeds, 128, text);
}

// Every frame. The generators that a replay left at a repeating seed get what the game gives them when they are made, once
// replayer, lockstep and editor are all off. This is the main thread, whose rand() was seeded. The generators inside the AI's
// objects (TASLoadClock.h) go with the next load.
void TasRandomOnFrame()
{
	static BOOL	s_seeded		= FALSE;
	const BOOL	seeded			= TASSolverSeeded();
	if (s_seeded && !seeded)
	{
		::Random.seed				(s32(CPU::GetCLK() & 0xffffffff));
		srand						(u32(CPU::QPC() & 0xffffffff));
		::Random32.seed				(u32(CPU::QPC() & 0xffffffff));
		if (g_sound_collection_storage)
			g_sound_collection_storage->reseed	();
		Msg							("- [tas] the random generators are seeded anew");
	}
	s_seeded						= seeded;
}

void TasPureRegister()
{
	row	("tas_lockstep",				&g_tas_lockstep, 0, lockstep_changed);
	row	("tas_replayer",				&g_tas_replayer);
	row	("tas_strafebot",				&g_tas_strafebot);
	row	("tas_cgaz",					&g_tas_cgaz);
	row	("tas_highlight_elevator_zone",	&g_tas_highlight_elevator_zone);
	row	("srm_show_position",			&g_srm_show_position);
	row	("tas_radar_exo_loot",			&g_tas_radar_exo_loot);
	row	("tas_grenade_stable",			&g_tas_grenade_stable);
	row	("tas_stamina_art_regen_true",	&g_tas_stamina_art_regen_true);
	row	("tas_ignore_item_collision",	&g_tas_ignore_item_collision);
	row	("tas_ghost_bullets",			&g_tas_ghost_bullets);
	// A test game in the background must run on without the focus; the switch itself is reported below.
	row	("tas_run_inactive",			&g_tas_run_inactive, 0, NULL, background_switch() ? 1 : 0);
	row	("tas_event_log",				&g_tas_event_log, 0, event_log_changed);
	row	("tas_test_world_log",			&g_tas_test_world_log);
	row	("srm_timer_stutter_threshold_ms",	&g_srm_timer_stutter_threshold_ms);

	// Without the ones above these do nothing.
	row	("tas_lockstep_realtime",		&g_tas_lockstep_realtime, SPR_HELPER);
	row	("tas_lockstep_auto",			&g_tas_lockstep_auto, SPR_HELPER);
	row	("tas_stamina_mapswitch",		&g_tas_stamina_mapswitch, SPR_HELPER);
	row	("tas_zone_crows",				&g_tas_zone_crows, SPR_HELPER);
	row	("tas_block_real_input",		&g_tas_block_real_input_cfg, SPR_HELPER);
	row	("tas_replayer_level_scripts",	&g_tas_replayer_level_scripts, SPR_HELPER);
	row	("tas_replayer_level_scripts_early",	&g_tas_replayer_level_scripts_early, SPR_HELPER);
	row	("tas_replayer_saveloaded_default",	&g_tas_replayer_saveloaded_default, SPR_HELPER);
	row	("tas_replayer_startcheck",		&g_tas_replayer_startcheck, SPR_HELPER);
	row	("tas_replayer_runcheck",		&g_tas_replayer_runcheck, SPR_HELPER);
	row	("tas_replayer_ui_isolation",	&g_tas_replayer_ui_isolation, SPR_HELPER);
	row	("tas_hardreload_entry_poses",	&g_tas_hardreload_entry_poses, SPR_HELPER);
	row	("tas_strafebot_side",			&g_tas_strafebot_side, SPR_HELPER);
	row	("tas_strafebot_kick_margin",	&g_tas_strafebot_kick_margin, SPR_HELPER | SPR_FLOAT);
	row	("tas_strafebot_band_margin",	&g_tas_strafebot_band_margin, SPR_HELPER | SPR_FLOAT);
	row	("tas_strafebot_nofrontback",	&g_tas_strafebot_nofrontback, SPR_HELPER);
	row	("tas_strafebot_log",			&g_tas_strafebot_log, SPR_HELPER);
	row	("tas_strafebot_debug",			&g_tas_strafebot_debug, SPR_HELPER);
	// Not tas_strafebot_smoothcam and _fadetime: only a write of the strafebot engages the smooth view, after() ends one that is
	// still held, and the first person view of a demo follows the variable.

	SrmPureAddBlocked	("tas_replayer_run", NULL);
	SrmPureAddBlocked	("tas_replayer_exec", NULL);
	SrmPureAddBlocked	("tas_replayer_reload", NULL);
	SrmPureAddBlocked	("tas_replayer_dump", NULL);
	SrmPureAddBlocked	("tas_replayer_selftest", NULL);
	SrmPureAddBlocked	("tas_editor*", NULL);
	SrmPureAddBlocked	("tas_trace", NULL);
	SrmPureAddBlocked	("tas_trace_stop", NULL);
	SrmPureAddBlocked	("tas_marker_point*", NULL);
	SrmPureAddBlocked	("tas_marker_zone*", NULL);
	SrmPureAddBlocked	("tas_marker_remove*", NULL);
	SrmPureAddBlocked	("tas_marker_list", NULL);
	SrmPureAddBlocked	("+trail", NULL);
	SrmPureAddBlocked	("-trail", NULL);
	SrmPureAddBlocked	("tas_strafebot_rearm", NULL);
	SrmPureAddBlocked	("quickhardload", NULL);
	SrmPureAddBlocked	("tas_autotest", TASTestFlag);
	SrmPureAddBlocked	("tas_test_*", TASTestFlag);
	SrmPureAddBlocked	("tas_editor_ui", TASTestFlag);		// the screenshots of a test

	SrmPureAddFact		("script", script_active);
	SrmPureAddFact		("markers", markers_active);
	SrmPureAddFact		("trace", trace_active);
	SrmPureAddFact		("dropped item without collision", stamp_active);
	SrmPureAddFact		("test file", test_file_active);
	SrmPureAddFact		("-tas_test", test_active);
	SrmPureAddFact		("-tas_background", background_active);
	SrmPureAddFact		("AI luck of a replay (load a save)", seeds_active, TRUE);

	SrmPureAddSwitch	(refuse, before, after);
	SRMDemoSetRandomSource	(TasRandomWords);
}
