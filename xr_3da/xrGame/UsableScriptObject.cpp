#include "stdafx.h"
#include "../TASEditorHost.h"
#include "tas_editor/TasEdWorld.h"
#include "UsableScriptObject.h"
#include "script_space.h"
#include "GameObject.h"
#include "script_game_object.h"
#include "script_callback_ex.h"
#include "game_object_space.h"

using namespace luabind;

CUsableScriptObject::CUsableScriptObject()
{
	m_bNonscriptUsable = true;
	set_tip_text_default();
}

CUsableScriptObject::~CUsableScriptObject()
{
}

bool CUsableScriptObject::use(CGameObject* who_use)
{
	VERIFY(who_use);
	CGameObject* pThis = smart_cast<CGameObject*>(this); VERIFY(pThis);
	
	// TAS editor, frozen world (spec 14): Lua is not entered on a frozen tick; the call is counted.
	if (g_tas_world_frozen)	TasEdWorldCountLua(eTasLuaUse);
	else					pThis->callback(GameObject::eUseObject)(pThis->lua_game_object(),who_use->lua_game_object());

	return true;
}

LPCSTR CUsableScriptObject::tip_text	()
{
	return *m_sTipText;
}
void CUsableScriptObject::set_tip_text	(LPCSTR new_text) 
{
	m_sTipText = new_text;
}
void CUsableScriptObject::set_tip_text_default () 
{
	m_sTipText = NULL;
}

bool CUsableScriptObject::nonscript_usable		()
{
	return m_bNonscriptUsable;
}
void CUsableScriptObject::set_nonscript_usable	(bool usable)
{
	m_bNonscriptUsable = usable;
}
