////////////////////////////////////////////////////////////////////////////
//	Module 		: autosave_manager.cpp
//	Created 	: 04.11.2004
//  Modified 	: 04.11.2004
//	Author		: Dmitriy Iassenev
//	Description : Autosave manager
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "autosave_manager.h"
#include "date_time.h"
#include "ai_space.h"
#include "level.h"
#include "xrMessages.h"
#include "hudmanager.h"

extern LPCSTR alife_section;

// tas_editor/TasEdSession.cpp: true while a TAS editor session or a start-state job exists (a job's
// level change writes the user's autosave once, aside and back; the periodic one must not add a
// second). Declared here: the session's header brings the C++ standard library.
bool TasEdSessionExists();
u32 TasEdSessionSerial();     // changes with every session that opens

CAutosaveManager::CAutosaveManager			()
{
	u32							hours,minutes,seconds;
	LPCSTR						section = alife_section;

	sscanf						(pSettings->r_string(section,"autosave_interval"),"%d:%d:%d",&hours,&minutes,&seconds);
	m_autosave_interval			= (u32)generate_time(1,1,1,hours,minutes,seconds);
	m_last_autosave_time		= Device.dwTimeGlobal;

	sscanf						(pSettings->r_string(section,"delay_autosave_interval"),"%d:%d:%d",&hours,&minutes,&seconds);
	m_delay_autosave_interval	= (u32)generate_time(1,1,1,hours,minutes,seconds);

	m_not_ready_count			= 0;

	shedule.t_min				= 5000;
	shedule.t_max				= 5000;
	shedule_register			();
}

CAutosaveManager::~CAutosaveManager			()
{
	shedule_unregister			();
}

float CAutosaveManager::shedule_Scale		()
{
	return						(.5f);
}

#include "UIGameCustom.h"
#include "Actor.h"
#include "MainMenu.h"

void CAutosaveManager::shedule_Update		(u32 dt)
{
	inherited::shedule_Update	(dt);

	if (!ai().get_alife())
		return;

	if (last_autosave_time() + autosave_interval() >= Device.dwTimeGlobal)
		return;

	// While a TAS editor session is open, frozen or live, nothing saves the game (spec F14): the
	// autosave stays due and happens after the session has given the game back. The postponement is
	// logged once per session (a session that ends with the level unloaded leaves no update behind
	// that could clear a flag, so the session's serial is compared).
	static u32 tas_postponed_serial = u32(-1);
	if (TasEdSessionExists()) {
		if (tas_postponed_serial != TasEdSessionSerial()) {
			Msg					("[tas_editor] autosave postponed");
			FlushLog			();
			tas_postponed_serial = TasEdSessionSerial();
		}
		return;
	}

	if (!g_actor || !ready_for_autosave() || !Actor()->g_Alive()) {
		delay_autosave			();
		return;
	}
		
	update_autosave_time		();

	string_path					temp;
	strconcat					(temp,Core.UserName,"_","autosave");
	NET_Packet					net_packet;
	net_packet.w_begin			(M_SAVE_GAME);
	net_packet.w_stringZ		(temp);
	net_packet.w_u8				(0);
	Level().Send				(net_packet,net_flags(TRUE));

	string_path					S1;
	strcat						(temp,".dds");
	FS.update_path				(S1,"$game_saves$",temp);

	MainMenu()->Screenshot		(IRender_interface::SM_FOR_GAMESAVE,S1);
	
	SDrawStaticStruct* s		= HUD().GetUI()->UIGame()->AddCustomStatic("autosave", true);
	s->m_endTime				= Device.fTimeGlobal+3.0f;// 3sec
}
