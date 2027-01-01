#include "stdafx.h"
#pragma hdrstop

#include "HardReload.h"
#include "HardReloadMachine.h"
#include "../xr_ioconsole.h"
#include "../x_ray.h"
#include "../SpeedrunTimer.h"
#include "../TASLockstep.h"
#include "Level.h"
#include "Actor.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_space.h"
#include "MainMenu.h"
#include "saved_game_wrapper.h"

// console_commands.cpp: the save name check of the "save" command.
bool valid_file_name(LPCSTR file_name);
// UIGameSP.cpp: TRUE while the level change prompt is open.
extern bool g_block_pause;

namespace
{
	// 1 is the fallback of ruling R8: the quickload is issued one unpaused frame after the save. The save is already
	// written then, so the result is the same. It is covered by the unit test and disabled.
	static const unsigned kLoadDelayFrames = 0;

	struct SContext
	{
		hardreload::SState	machine;
		string256			save_name;		// the save to full-load, lower case
		string256			quicksave;		// <user>_quicksave, lower case

		SContext()
		{
			hardreload::Reset(machine, kLoadDelayFrames);
			save_name[0]	= 0;
			quicksave[0]	= 0;
		}
	};

	SContext& context()
	{
		static SContext s_context;
		return s_context;
	}

	struct SFileStat
	{
		bool		exists;
		u32			size;
		FILETIME	time;
	};

	// The save's file before and after the "save" command: any difference means the save was written.
	SFileStat save_file_stat(LPCSTR name)
	{
		SFileStat						result;
		ZeroMemory						(&result, sizeof(result));
		string_path						relative, path;
		strconcat						(relative, name, SAVE_EXTENSION);
		FS.update_path					(path, "$game_saves$", relative);
		WIN32_FILE_ATTRIBUTE_DATA		data;
		if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data) || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
			return result;
		result.exists					= true;
		result.size						= data.nFileSizeHigh ? u32(-1) : data.nFileSizeLow;
		result.time						= data.ftLastWriteTime;
		return result;
	}

	bool same_stat(const SFileStat& a, const SFileStat& b)
	{
		return a.exists == b.exists && a.size == b.size && a.time.dwLowDateTime == b.time.dwLowDateTime
			&& a.time.dwHighDateTime == b.time.dwHighDateTime;
	}

	void unpause()
	{
		if (Device.Paused())
			Device.Pause				(FALSE, TRUE, TRUE, "quickhardload");
	}

	bool level_ready()
	{
		return g_pGameLevel && g_pGameLevel->bReady;
	}

	LPCSTR server_options()
	{
		if (!level_ready())
			return "";
		LPCSTR options					= *Level().m_caServerOptions;
		return options ? options : "";
	}

	hardreload::SInput build_input()
	{
		hardreload::SInput				in;
		in.level						= !g_pGameLevel ? hardreload::eLevelNone
			: (g_pGameLevel->bReady ? hardreload::eLevelReady : hardreload::eLevelNotReady);
		in.paused						= !!Device.Paused();
		in.actor						= hardreload::eActorNone;
		in.options_match				= false;
		if (in.level == hardreload::eLevelReady) {
			if (g_actor)
				in.actor				= Actor()->g_Alive() ? hardreload::eActorAlive : hardreload::eActorDead;
			// The level must be the one of the requested save: its server options start with "<save_name>/".
			string512					prefix;
			strconcat					(prefix, context().save_name, "/");
			in.options_match			= 0 == _strnicmp(server_options(), prefix, xr_strlen(prefix));
		}
		return in;
	}

	void apply(unsigned actions)
	{
		SContext& c						= context();
		if (actions & hardreload::eDoAbort) {
			if (c.machine.abort == hardreload::eAbortForeignLoad)
				Msg						("! quickhardload aborted: %s ('%s')", hardreload::AbortText(c.machine.abort), server_options());
			else
				Msg						("! quickhardload aborted: %s", hardreload::AbortText(c.machine.abort));
			if (actions & hardreload::eDoUnpause)
				unpause					();
			g_tas_hard_reload_busy		= FALSE;
			FlushLog					();
			return;
		}
		if (actions & hardreload::eDoPause) {
			if (!Device.Paused())
				Device.Pause			(TRUE, TRUE, TRUE, "quickhardload");
			if (actions & hardreload::eDoRepauseLog)
				Msg						("* quickhardload: paused again");
			else
				Msg						("* quickhardload: paused on the first frame of the level");
		}
		if (actions & hardreload::eDoUnpause)
			unpause						();
		if (actions & hardreload::eDoSave) {
			const SFileStat before		= save_file_stat(c.quicksave);
			// Its frames are load gaps already: the timer's hand-reload span must not take this save as a dead one.
			SpeedrunTimerHandReloadCancel	();
			Console->Execute			("save");
			const SFileStat after		= save_file_stat(c.quicksave);
			const bool written			= !same_stat(before, after);
			const unsigned more			= hardreload::SaveResult(c.machine, written);
			if (more & hardreload::eDoAbort) {
				apply					(more);
				return;
			}
			if (written)
				Msg						("* quickhardload: '%s' saved", c.quicksave);
			actions						|= more;
		}
		if (actions & hardreload::eDoLoad) {
			string512					command;
			Msg							("* quickhardload: loading '%s'", c.quicksave);
			strconcat					(command, "load ", c.quicksave);
			Console->Execute			(command);
		}
		if (actions & hardreload::eDoFinish) {
			g_tas_hard_reload_busy		= FALSE;
			++g_tas_hard_reload_done;
			Msg							("* quickhardload: done");
			FlushLog					();
		}
		if (actions & hardreload::eDoGap)
			SpeedrunTimerNotifyLoadGap	();
	}

	void refuse(LPCSTR reason)
	{
		Msg								("! quickhardload refused: %s", reason);
	}
}

void HardReloadRequest(LPCSTR args)
{
	SContext& c							= context();
	string256							name;
	name[0]								= 0;
	if (args)
		sscanf							(args, "%255s", name);
	if (!xr_strlen(name))
		strconcat						(name, Core.UserName, "_", "quicksave");

	if (hardreload::Busy(c.machine))				{ refuse("already running"); return; }
	if (!level_ready())								{ refuse("no level is loaded"); return; }
	if (!IsGameTypeSingle())						{ refuse("single player only"); return; }
	if (pApp->IsLoading())							{ refuse("a load is in progress"); return; }
	if (!ai().get_alife())							{ refuse("ALife simulator has not been started"); return; }
	if (MainMenu()->IsActive())						{ refuse("the main menu is open"); return; }
	if (g_block_pause)								{ refuse("the level change prompt is open"); return; }
	if (!valid_file_name(name)) {
		string512						reason;
		_snprintf_s						(reason, sizeof(reason), _TRUNCATE, "invalid save name '%s'", name);
		refuse							(reason);
		return;
	}
	if (!CSavedGameWrapper::saved_game_exist(name)) {
		string512						reason;
		_snprintf_s						(reason, sizeof(reason), _TRUNCATE, "cannot find saved game '%s'", name);
		refuse							(reason);
		return;
	}

	// The full load must not start paused: the machine sets its own pause on the level's first frame.
	unpause								();
	strcpy_s							(c.save_name, name);
	xr_strlwr							(c.save_name);
	strconcat							(c.quicksave, Core.UserName, "_", "quicksave");
	xr_strlwr							(c.quicksave);
	hardreload::Accept					(c.machine);
	g_tas_hard_reload_busy				= TRUE;

	// The same full load as the editor's (tased::LoadGameSave): the level is rebuilt from the save, so all spawns
	// run in the new level's first frame.
	string512							server;
	strconcat							(server, c.save_name, "/single/alife");
	Engine.Event.Defer					("KERNEL:disconnect");
	Engine.Event.Defer					("KERNEL:start", size_t(xr_strdup(server)), size_t(xr_strdup("localhost")));
	Msg									("* quickhardload: full load of '%s'", c.save_name);
}

void HardReloadPoll()
{
	SContext& c							= context();
	if (!hardreload::Busy(c.machine))
		return;
	apply								(hardreload::Poll(c.machine, build_input()));
}

void HardReloadAct()
{
	SContext& c							= context();
	if (!hardreload::Busy(c.machine))
		return;
	apply								(hardreload::Act(c.machine, build_input()));
}

void HardReloadOnQuickLoadDone()
{
	SContext& c							= context();
	if (!hardreload::Busy(c.machine))
		return;
	apply								(hardreload::QuickLoadRan(c.machine));
}
