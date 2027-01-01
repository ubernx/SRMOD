////////////////////////////////////////////////////////////////////////////
//	Module 		: script_binder.cpp
//	Created 	: 26.03.2004
//  Modified 	: 26.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Script objects binder
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "script_space.h"
#include "ai_space.h"
#include "script_engine.h"
#include "script_binder.h"
#include "xrServer_Objects_ALife.h"
#include "script_binder_object.h"
#include "script_game_object.h"
#include "gameobject.h"
#include "level.h"
#include "../TASEditorHost.h"
#include "tas_editor/TasEdWorld.h"
#include "clsid_game.h"

// Lifetime notes for the actor's script binder: an actor saved without it gives a save whose load
// aborts ("SAVE FILE IS CORRUPT"). One line per event, the actor only.
static bool binder_is_actor(CScriptBinder* binder)
{
	CGameObject*		game_object = smart_cast<CGameObject*>(binder);
	return				game_object && game_object->CLS_ID == CLSID_OBJECT_ACTOR;
}

//#define DBG_DISABLE_SCRIPTS

CScriptBinder::CScriptBinder		()
{
	init					();
}

CScriptBinder::~CScriptBinder		()
{
	VERIFY					(!m_object);
}

void CScriptBinder::init			()
{
	m_object				= 0;
}

void CScriptBinder::clear			()
{
	if (binder_is_actor(this))
		Msg					("! actor script binder: clear (%p)",m_object);
	try {
		xr_delete			(m_object);
	}
	catch(...) {
		m_object			= 0;
	}
	init					();
}

void CScriptBinder::reinit			()
{
#ifdef DEBUG_MEMORY_MANAGER
	u32									start = 0;
	if (g_bMEMO)
		start							= Memory.mem_usage();
#endif // DEBUG_MEMORY_MANAGER
	if (m_object) {
		try {
			m_object->reinit	();
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in reinit, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}
#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO) {
//		lua_gc				(ai().script_engine().lua(),LUA_GCCOLLECT,0);
//		lua_gc				(ai().script_engine().lua(),LUA_GCCOLLECT,0);
		Msg					("CScriptBinder::reinit() : %d",Memory.mem_usage() - start);
	}
#endif // DEBUG_MEMORY_MANAGER
}

void CScriptBinder::Load			(LPCSTR section)
{
}

void CScriptBinder::reload			(LPCSTR section)
{
#ifdef DEBUG_MEMORY_MANAGER
	u32									start = 0;
	if (g_bMEMO)
		start							= Memory.mem_usage();
#endif // DEBUG_MEMORY_MANAGER
#ifndef DBG_DISABLE_SCRIPTS
	VERIFY					(!m_object);
	if (!pSettings->line_exist(section,"script_binding"))
		return;
	
	luabind::functor<void>	lua_function;
	if (!ai().script_engine().functor(pSettings->r_string(section,"script_binding"),lua_function)) {
		ai().script_engine().script_log	(ScriptStorage::eLuaMessageTypeError,"function %s is not loaded!",pSettings->r_string(section,"script_binding"));
		// Release drops script_log; an object left without its binder saves without the binder's
		// data, and the save then fails to load ("SAVE FILE IS CORRUPT" for the actor).
		Msg					("! [LUA] function %s is not loaded, [%s] has no script binder",pSettings->r_string(section,"script_binding"),section);
		return;
	}
	
	CGameObject				*game_object = smart_cast<CGameObject*>(this);

	try {
		lua_function		(game_object ? game_object->lua_game_object() : 0);
	}
	catch(...) {
		Msg					("! script binder of [%s]: exception in reload, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
		clear				();
		return;
	}
	if (binder_is_actor(this))
		Msg					("* actor script binder: reload %s gives %p",pSettings->r_string(section,"script_binding"),m_object);

	if (m_object) {
		try {
			m_object->reload(section);
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in reload, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}
#endif
#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO) {
//		lua_gc				(ai().script_engine().lua(),LUA_GCCOLLECT,0);
//		lua_gc				(ai().script_engine().lua(),LUA_GCCOLLECT,0);
		Msg					("CScriptBinder::reload() : %d",Memory.mem_usage() - start);
	}
#endif // DEBUG_MEMORY_MANAGER
}

BOOL CScriptBinder::net_Spawn		(CSE_Abstract* DC)
{
#ifdef DEBUG_MEMORY_MANAGER
	u32									start = 0;
	if (g_bMEMO)
		start							= Memory.mem_usage();
#endif // DEBUG_MEMORY_MANAGER
	CSE_Abstract			*abstract = (CSE_Abstract*)DC;
	CSE_ALifeObject			*object = smart_cast<CSE_ALifeObject*>(abstract);
	if (object && m_object) {
		try {
			return			((BOOL)m_object->net_Spawn(object));
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in net_Spawn, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}

#ifdef DEBUG_MEMORY_MANAGER
	if (g_bMEMO) {
//		lua_gc				(ai().script_engine().lua(),LUA_GCCOLLECT,0);
//		lua_gc				(ai().script_engine().lua(),LUA_GCCOLLECT,0);
		Msg					("CScriptBinder::net_Spawn() : %d",Memory.mem_usage() - start);
	}
#endif // DEBUG_MEMORY_MANAGER

	return					(TRUE);
}

void CScriptBinder::net_Destroy		()
{
	if (binder_is_actor(this))
		Msg					("* actor script binder: net_Destroy (%p)",m_object);
	if (m_object) {
#ifdef _DEBUG
		Msg						("* Core object %s is UNbinded from the script object",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
#endif // _DEBUG
		try {
			m_object->net_Destroy	();
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in net_Destroy, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}
	xr_delete				(m_object);
}

void CScriptBinder::set_object		(CScriptBinderObject *object)
{
	if (IsGameTypeSingle()) {
		VERIFY2				(!m_object,"Cannot bind to the object twice!");
#ifdef _DEBUG
		Msg					("* Core object %s is binded with the script object",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
#endif // _DEBUG
		m_object			= object;
	}
	else {
		// The script object is dropped here (it is not bound, so nothing saves its data).
		Msg					("! script binder of [%s] is not bound: the game type is not single",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
	}
}

void CScriptBinder::shedule_Update	(u32 time_delta)
{
	// TAS editor, frozen world (spec 7.3): the binder's update is not called, only counted. In a frozen
	// tick only the actor's scheduled update runs, so this is the actor's binder.
	if (m_object && g_tas_world_frozen) {
		TasEdWorldCountLua	(eTasLuaBinder);
		return;
	}
	if (m_object) {
		try {
			m_object->shedule_Update	(time_delta);
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in shedule_Update, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}
}

void CScriptBinder::save			(NET_Packet &output_packet)
{
	if (m_object) {
		try {
			m_object->save	(&output_packet);
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in save, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}
}

void CScriptBinder::load			(IReader &input_packet)
{
	if (m_object) {
		try {
			m_object->load	(&input_packet);
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in load, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}
}

BOOL CScriptBinder::net_SaveRelevant()
{
	if (m_object) {
		try {
			return			(m_object->net_SaveRelevant());
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in net_SaveRelevant, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}
	return							(FALSE);
}

void CScriptBinder::net_Relcase		(CObject *object)
{
	CGameObject						*game_object = smart_cast<CGameObject*>(object);
	if (m_object && game_object) {
		try {
			m_object->net_Relcase	(game_object->lua_game_object());
		}
		catch(...) {
			Msg					("! script binder of [%s]: exception in net_Relcase, the binder is dropped",smart_cast<CGameObject*>(this) ? *smart_cast<CGameObject*>(this)->cName() : "");
			clear			();
		}
	}
}
