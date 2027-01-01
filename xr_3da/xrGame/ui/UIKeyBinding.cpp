#include "StdAfx.h"
#include "UIKeyBinding.h"
#include "UIXmlInit.h"
#include "xrUIXmlParser.h"
#include "UIEditKeyBind.h"
#include "UIScrollView.h"
#include "../xr_level_controller.h"
#include "../string_table.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "UIEditorKeyBind.h"
#include "../tas_editor/core/TasEdKeys.h"

namespace
{
	struct SSpeedrunBindingDesc
	{
		LPCSTR	label;
		LPCSTR	action;
	};

	SSpeedrunBindingDesc g_speedrunBindings[] =
	{
		{ "Time accel", 	"time_accel" },
		{ "Time deccel", 	"time_deccel" },
		{ "Quicksave", 	"quicksave" },
		{ "Quickload", 	"quickload" },
		{ "Timer start / split", "timer_start_split" },
		{ "Timer reset", 	"timer_reset" },
		{ "Timer skip", 	"timer_skip" },
		{ "Timer undo", 	"timer_undo" },
		{ "TAS replayer run", "tas_replayer_run" },
		{ "TAS replayer stop", "tas_replayer_stop" },
		{ NULL, 			NULL }
	};

	CUIKeyBinding* s_current = NULL;	// the page built last (tas_editor_options)

	CUIStatic* add_keybinding_label(CUIXml& xml_doc_ui, LPCSTR path_ui, CUIScrollView* scroll_wnd, LPCSTR text, bool bGroup)
	{
		string256	buf;
		CUIStatic*	pItem = xr_new<CUIStatic>();
		CUIXmlInit::InitStatic(xml_doc_ui, strconcat(buf, path_ui, bGroup ? ":scroll_view:item_group" : ":scroll_view:item_key"), 0, pItem);
		pItem->SetText(text);
		scroll_wnd->AddWindow(pItem, true);
		return pItem;
	}

	void add_keybinding_item(CUIXml& xml_doc_ui, LPCSTR path_ui, CUIScrollView* scroll_wnd, CUILabel (&headers)[3], LPCSTR text, LPCSTR action)
	{
		string256	buf;
		CUIStatic*	pItem = xr_new<CUIStatic>();
		CUIXmlInit::InitStatic(xml_doc_ui, strconcat(buf, path_ui, ":scroll_view:item_key"), 0, pItem);
		pItem->SetText(text);
		scroll_wnd->AddWindow(pItem, true);

		float item_width			= headers[1].GetWidth() - 3.0f;
		float item_pos				= headers[1].GetWndPos().x;
		CUIEditKeyBind* pEditKB		= xr_new<CUIEditKeyBind>(true); pEditKB->SetAutoDelete(true);
		pEditKB->Init				(item_pos, 0, item_width, pItem->GetWndSize().y);
		pEditKB->Register			(action, "key_binding");
		pItem->AttachChild			(pEditKB);

		item_width					= headers[2].GetWidth() - 3.0f;
		item_pos					= headers[2].GetWndPos().x;
		pEditKB						= xr_new<CUIEditKeyBind>(false); pEditKB->SetAutoDelete(true);
		pEditKB->Init				(item_pos, 0, item_width, pItem->GetWndSize().y);
		pEditKB->Register			(action, "key_binding");
		pItem->AttachChild			(pEditKB);
	}

	// A row of the TAS Editor group: the title of the editor's action ("(Ctrl+)" appended for those
	// done with Ctrl) and its two key boxes, at the columns of the other groups. The boxes read and
	// write the editor's key table only (UIEditorKeyBind.h).
	void add_editor_keybinding_item(CUIXml& xml_doc_ui, LPCSTR path_ui, CUIScrollView* scroll_wnd, CUILabel (&headers)[3], int action)
	{
		const tased::SActionInfo& info = tased::ActionInfo(tased::EEditorAction(action));
		string256	title;
		strconcat	(title, info.title, info.ctrl ? " (Ctrl+)" : "");
		string256	buf;
		CUIStatic*	pItem = xr_new<CUIStatic>();
		CUIXmlInit::InitStatic(xml_doc_ui, strconcat(buf, path_ui, ":scroll_view:item_key"), 0, pItem);
		pItem->SetText(title);
		scroll_wnd->AddWindow(pItem, true);

		for (int slot = 0; slot < 2; ++slot)
		{
			CUIEditorKeyBind* pEditKB	= xr_new<CUIEditorKeyBind>(action, slot); pEditKB->SetAutoDelete(true);
			pEditKB->Init				(headers[1 + slot].GetWndPos().x, 0, headers[1 + slot].GetWidth() - 3.0f, pItem->GetWndSize().y);
			pEditKB->Register			(info.id, "key_binding");
			pItem->AttachChild			(pEditKB);
		}
	}

	bool is_speedrun_action(LPCSTR action)
	{
		for (int i = 0; g_speedrunBindings[i].action; ++i)
			if (!xr_strcmp(action, g_speedrunBindings[i].action))
				return true;

		return false;
	}
}

CUIKeyBinding::CUIKeyBinding()
{
	for (int i=0; i<3; i++)
		AttachChild		(&m_header[i]);

	AttachChild			(&m_frame);
	s_current			= this;
}

CUIKeyBinding::~CUIKeyBinding()
{
	if (s_current == this)
		s_current		= NULL;
}

CUIKeyBinding* CUIKeyBinding::Current()
{
	return s_current;
}

void CUIKeyBinding::DumpGroups()
{
	for (u32 i = 0; i < m_scroll_wnd->GetSize(); ++i)
	{
		CUIWindow* item	= m_scroll_wnd->GetItem(i);
		for (u32 g = 0; g < m_groups.size(); ++g)
			if (m_groups[g] == item)
				Msg		("[tas_editor] options group %u %s", i, m_groups[g]->GetText());
	}
	Msg					("[tas_editor] options items=%u", m_scroll_wnd->GetSize());
}

bool CUIKeyBinding::ScrollToRow(CUIWindow* item, bool centre)
{
	for (u32 i = 0; i < m_scroll_wnd->GetSize(); ++i)
		if (m_scroll_wnd->GetItem(i) == item)
		{
			const float above	= centre ? (m_scroll_wnd->GetHeight() - item->GetHeight()) * 0.5f : 0.0f;
			m_scroll_wnd->SetScrollPos(iFloor(item->GetWndPos().y - above));
			return true;
		}
	return false;
}

bool CUIKeyBinding::ScrollToGroup(LPCSTR title)
{
	for (u32 g = 0; g < m_groups.size(); ++g)
		if (title && m_groups[g]->GetText() && !_stricmp(m_groups[g]->GetText(), title))     // the console lowercases its arguments
			return ScrollToRow(m_groups[g], true);
	return false;
}

void CUIKeyBinding::InitFromXml(CUIXml& xml_doc, LPCSTR path)
{
	CUIXmlInit::InitWindow		(xml_doc, path, 0, this);
	string256					buf;
	m_scroll_wnd				= xr_new<CUIScrollView>(); m_scroll_wnd->SetAutoDelete(true); AttachChild(m_scroll_wnd);
	CUIXmlInit::InitScrollView	(xml_doc, strconcat(buf,path,":scroll_view"),0, m_scroll_wnd);

	CUIXmlInit::InitFrameWindow	(xml_doc, strconcat(buf,path,":frame"),		0, &m_frame);
	CUIXmlInit::InitLabel		(xml_doc, strconcat(buf,path,":header_1"),	0, &m_header[0]);
	CUIXmlInit::InitLabel		(xml_doc, strconcat(buf,path,":header_2"),	0, &m_header[1]);
	CUIXmlInit::InitLabel		(xml_doc, strconcat(buf,path,":header_3"),	0, &m_header[2]);

	FillUpList					(xml_doc, path);
}

void CUIKeyBinding::FillUpList(CUIXml& xml_doc_ui, LPCSTR path_ui)
{
	string256		buf;
	CUIXml			xml_doc;
	xml_doc.Init							(CONFIG_PATH, UI_PATH, "ui_keybinding.xml");

	int groupsCount = xml_doc.GetNodesNum	("",0,"group");

	for (int i = 0; i<groupsCount; i++)
	{
		// add group
		shared_str grp_name					= xml_doc.ReadAttrib("group",i,"name");
		R_ASSERT							(xr_strlen(grp_name));

		CUIStatic* pItem					= xr_new<CUIStatic>();
		CUIXmlInit::InitStatic				(xml_doc_ui, strconcat(buf,path_ui,":scroll_view:item_group"),	0, pItem);
		pItem->SetTextST					(grp_name.c_str());
		m_scroll_wnd->AddWindow				(pItem, true);
		m_groups.push_back					(pItem);

		// add group items
		int commandsCount					= xml_doc.GetNodesNum("group",i,"command");
		XML_NODE* tab_node					= xml_doc.NavigateToNode("group",i);
		xml_doc.SetLocalRoot				(tab_node);

		for (int j = 0; j<commandsCount; j++)
		{
			// first field of list item
			shared_str command_id			= xml_doc.ReadAttrib("command",j,"id");

			pItem							= xr_new<CUIStatic>();
			CUIXmlInit::InitStatic			(xml_doc_ui, strconcat(buf,path_ui,":scroll_view:item_key"),	0, pItem);
			pItem->SetTextST				(command_id.c_str());
			m_scroll_wnd->AddWindow			(pItem, true);

			shared_str exe					= xml_doc.ReadAttrib("command",j,"exe");

#ifdef DEBUG
			if ( kNOTBINDED == action_name_to_id(*exe) )
			{
				Msg("action [%s] not exist. update data",exe.c_str());
				continue;
			}
#endif
			
			float item_width				= m_header[1].GetWidth()-3.0f;
			float item_pos					= m_header[1].GetWndPos().x;
			CUIEditKeyBind* pEditKB			= xr_new<CUIEditKeyBind>(true);pEditKB->SetAutoDelete(true);
			pEditKB->Init					(item_pos, 0, item_width, pItem->GetWndSize().y);
			pEditKB->Register				(*exe,"key_binding");
			pItem->AttachChild				(pEditKB);

			item_width						= m_header[2].GetWidth()-3.0f;
			item_pos						= m_header[2].GetWndPos().x;
			pEditKB							= xr_new<CUIEditKeyBind>(false);pEditKB->SetAutoDelete(true);
			pEditKB->Init					(item_pos, 0, item_width, pItem->GetWndSize().y);
			pEditKB->Register				(*exe,"key_binding");
			pItem->AttachChild				(pEditKB);
		}
		xml_doc.SetLocalRoot				(xml_doc.GetRoot());
	}

	m_groups.push_back					(add_keybinding_label(xml_doc_ui, path_ui, m_scroll_wnd, "Speedrun Mod", true));
	for (int i = 0; g_speedrunBindings[i].action; ++i)
	{
#ifdef DEBUG
		if (kNOTBINDED == action_name_to_id(g_speedrunBindings[i].action))
		{
			Msg("action [%s] not exist. update data", g_speedrunBindings[i].action);
			continue;
		}
#endif
		add_keybinding_item				(xml_doc_ui, path_ui, m_scroll_wnd, m_header, g_speedrunBindings[i].label, g_speedrunBindings[i].action);
	}

	// The TAS editor's own keys, directly beneath the Speedrun Mod group (spec 15, G5, U6).
	m_groups.push_back					(add_keybinding_label(xml_doc_ui, path_ui, m_scroll_wnd, "TAS Editor", true));
	for (int a = 0; a < tased::eActCount; ++a)
		add_editor_keybinding_item		(xml_doc_ui, path_ui, m_scroll_wnd, m_header, a);
#ifdef DEBUG
    CheckStructure							(xml_doc);
#endif
}

#ifdef DEBUG
void CUIKeyBinding::CheckStructure(CUIXml& xml_doc)
{
	bool first = true;
	CUIStatic*	pItem = false;
	
	for (int i=0; true; i++)
	{
		LPCSTR action_name = actions[i].action_name;
		if (action_name)
		{
			if (IsActionExist(action_name, xml_doc) || is_speedrun_action(action_name))
				continue;
			else
			{
				if (first)
				{
					pItem					= xr_new<CUIStatic>();
					pItem->SetWndPos		(Fvector2().set(0,0));
					pItem->SetWndSize		(Fvector2().set(m_scroll_wnd->GetWndSize().x,20.0f));
					pItem->SetText			("NEXT ITEMS NOT DESCRIBED IN COMMAND DESC LIST");
					m_scroll_wnd->AttachChild(pItem);
					first					= false;
				}

				pItem						= xr_new<CUIStatic>();
				pItem->SetWndPos			(Fvector2().set(0,0));
				pItem->SetWndSize			(Fvector2().set(m_scroll_wnd->GetWndSize().x,20.0f));
				pItem->SetText				(action_name);
				m_scroll_wnd->AttachChild	(pItem);
			}
		}
		else
			break;				
	}
}

bool CUIKeyBinding::IsActionExist(LPCSTR action, CUIXml& xml_doc)
{
	bool ret = false;
	int groupsCount = xml_doc.GetNodesNum("",0,"group");

	for (int i = 0; i<groupsCount; i++){
		// add group items
		int commandsCount = xml_doc.GetNodesNum("group",i,"command");
		XML_NODE* tab_node = xml_doc.NavigateToNode("group",i);
		xml_doc.SetLocalRoot(tab_node);

		for (int j = 0; j<commandsCount; j++){
			// first field of list item
			shared_str command_id = xml_doc.ReadAttrib("command",j,"exe");
			if (0 == xr_strcmp(action, *command_id))
			{
				ret = true;
				break;
			}
		}
		xml_doc.SetLocalRoot(xml_doc.GetRoot());
		if (ret)
			break;
	}
	return ret;
}
#endif
