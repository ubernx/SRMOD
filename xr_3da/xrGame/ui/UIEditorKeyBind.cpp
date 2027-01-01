#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)

#include "UIEditorKeyBind.h"
#include "UIKeyBinding.h"
#include "UIColorAnimatorWrapper.h"
#include "UITabControl.h"
#include "UIDialogWnd.h"
#include "../tas_editor/core/TasEdKeys.h"
#include "../tas_editor/TasEdInput.h"
#include "../xr_level_controller.h"
#include "../object_broker.h"
#include "../MainMenu.h"
#include "../UICursor.h"
#include "../ui_base.h"
#include "../../xr_ioconsole.h"
#include "../../xr_ioc_cmd.h"

u32 cut_string_by_length(CGameFont* pFont, LPCSTR src, LPSTR dst, u32 dst_size, float length);   // UIEditKeyBind.cpp

namespace
{
	using namespace tased;

	const char* const c_log_prefix = "[tas_editor]";

	xr_vector<CUIEditorKeyBind*> s_rows;     // every editor key box that exists, in the order of creation

	bool same_key(LPCSTR a, LPCSTR b)
	{
		return !_stricmp(a ? a : "", b ? b : "");
	}
}

CUIEditorKeyBind::CUIEditorKeyBind(int action, int slot)
{
	m_action					= action;
	m_slot						= slot;
	m_bEditMode					= false;
	m_bChanged					= false;
	m_pAnimation				= xr_new<CUIColorAnimatorWrapper>("ui_map_area_anim");
	m_pAnimation->Cyclic		(true);
	m_lines.SetTextComplexMode	(false);
	s_rows.push_back			(this);
}

CUIEditorKeyBind::~CUIEditorKeyBind()
{
	xr_vector<CUIEditorKeyBind*>::iterator it = std::find(s_rows.begin(), s_rows.end(), this);
	if (it != s_rows.end())
		s_rows.erase			(it);
	delete_data					(m_pAnimation);
}

void CUIEditorKeyBind::SetText(const char* text)
{
	if (!text || 0 == xr_strlen(text))
		CUILabel::SetText		("---");
	else
	{
		string256				buff;
		cut_string_by_length	(CUILinesOwner::GetFont(), text, buff, sizeof(buff), GetWidth());
		CUILabel::SetText		(buff);
	}
}

void CUIEditorKeyBind::Init(float x, float y, float width, float height)
{
	CUILabel::Init				(x, y, width, height);
	InitTexture					("ui_options_string");
}

void CUIEditorKeyBind::InitTexture(LPCSTR texture, bool horizontal)
{
	CUILabel::InitTexture		(texture, horizontal);
}

void CUIEditorKeyBind::ShowKey()
{
	_keyboard* kb				= m_key.empty() ? NULL : keyname_to_ptr(m_key.c_str());
	SetText						(kb ? kb->key_local_name.c_str() : NULL);
}

void CUIEditorKeyBind::EndEdit()
{
	m_bEditMode					= false;
	m_lines.SetTextColor		(subst_alpha(m_lines.GetTextColor(), color_get_A(0xffffffff)));
}

void CUIEditorKeyBind::OnFocusLost()
{
	CUILabel::OnFocusLost		();
	EndEdit						();
}

// A captured key: refused keys (Esc, the console key, mouse1, mouse3, mouse2 for an action but Look)
// end the capture and change nothing; otherwise the key leaves every other editor box of the same
// set (actions with Ctrl or without) and this box shows it. The table itself changes on Accept.
void CUIEditorKeyBind::Capture(LPCSTR key_name)
{
	SKeyTable probe				= InputKeys();
	BindKey						(probe, EEditorAction(m_action), m_slot, key_name);
	if (!same_key(probe.key[m_action][m_slot].c_str(), key_name))
	{
		EndEdit					();
		return;
	}
	const bool ctrl				= ActionInfo(EEditorAction(m_action)).ctrl;
	for (u32 i = 0; i < s_rows.size(); ++i)
	{
		CUIEditorKeyBind* row	= s_rows[i];
		if (row == this || ActionInfo(EEditorAction(row->m_action)).ctrl != ctrl || !same_key(row->m_key.c_str(), key_name))
			continue;
		row->m_key				= "";
		row->m_bChanged			= true;
		row->ShowKey			();
	}
	m_key						= probe.key[m_action][m_slot].c_str();
	m_bChanged					= true;
	ShowKey						();
	EndEdit						();
}

bool CUIEditorKeyBind::OnMouseDown(int mouse_btn)
{
	if (m_bEditMode)
	{
		_keyboard* kb			= dik_to_ptr(mouse_btn, true);
		if (kb)
			Capture				(kb->key_name);
		else
			EndEdit				();
		return					true;
	}
	if (mouse_btn == MOUSE_1)
		m_bEditMode				= m_bCursorOverWindow;
	return CUILabel::OnMouseDown(mouse_btn);
}

bool CUIEditorKeyBind::OnKeyboard(int dik, EUIMessages keyboard_action)
{
	if (dik == MOUSE_1 || dik == MOUSE_2 || dik == MOUSE_3)
		return false;
	if (CUILabel::OnKeyboard(dik, keyboard_action))
		return true;
	if (!m_bEditMode)
		return false;
	if (keyboard_action != WINDOW_KEY_PRESSED)
		return true;
	_keyboard* kb				= dik_to_ptr(dik, true);
	if (kb)                     // a key the engine has no name for keeps the capture, as in CUIEditKeyBind
		Capture					(kb->key_name);
	return true;
}

void CUIEditorKeyBind::Update()
{
	CUILabel::Update			();
	m_bTextureAvailable			= m_bCursorOverWindow;
	if (m_bEditMode)
	{
		m_pAnimation->Update	();
		m_lines.SetTextColor	(subst_alpha(m_lines.GetTextColor(), color_get_A(m_pAnimation->GetColor())));
	}
}

// The dialog's open and its Default button both end here (the install's Lua calls
// SetCurrentValues("key_binding") for both). Either way the box shows the stored key and counts as
// unchanged (spec U6, manual 11.5): Default puts the game's bindings back and leaves the editor's
// keys alone, it only drops editor changes on the page that were not accepted yet. The editor's keys
// go back to their defaults by "tas_editor_keys_default".
void CUIEditorKeyBind::SetCurrentValue()
{
	m_key						= InputKeys().key[m_action][m_slot].c_str();
	m_bChanged					= false;
	EndEdit						();
	ShowKey						();
}

// Accept: the first changed box writes the whole group into the editor's table, the slots that
// lose or change their key first, then the new keys, so that no move of the table takes a key from
// a box that keeps it. Every box is then unchanged, and SaveValues skips the others.
void CUIEditorKeyBind::SaveValue()
{
	string256					error;
	bool ok						= true;
	for (int pass = 0; pass < 2; ++pass)
		for (u32 i = 0; i < s_rows.size(); ++i)
		{
			CUIEditorKeyBind* row	= s_rows[i];
			const std::string& now	= InputKeys().key[row->m_action][row->m_slot];
			if (same_key(now.c_str(), row->m_key.c_str()))
				continue;
			LPCSTR id			= ActionInfo(EEditorAction(row->m_action)).id;
			const bool done		= pass == 0 ? (now.empty() || InputBindKey(id, row->m_slot, "none", error))
									: (row->m_key.empty() || InputBindKey(id, row->m_slot, row->m_key.c_str(), error));
			if (!done)
			{
				Msg				("%s error: options: %s", c_log_prefix, error);
				ok				= false;
			}
		}
	for (u32 i = 0; i < s_rows.size(); ++i)
		s_rows[i]->m_bChanged	= false;
	if (ok)
		Msg						("%s options keys saved", c_log_prefix);
	FlushLog					();
}

void CUIEditorKeyBind::OnMessage(const char* message)
{
	// The gameplay boxes' "action=key" messages never concern the editor's table.
}

bool CUIEditorKeyBind::IsChanged()
{
	return m_bChanged;
}

u32 CUIEditorKeyBind::RowCount()
{
	return s_rows.size();
}

CUIEditorKeyBind* CUIEditorKeyBind::Row(u32 index)
{
	return index < s_rows.size() ? s_rows[index] : NULL;
}

CUIEditorKeyBind* CUIEditorKeyBind::Find(int action, int slot)
{
	for (u32 i = 0; i < s_rows.size(); ++i)
		if (s_rows[i]->m_action == action && s_rows[i]->m_slot == slot)
			return s_rows[i];
	return NULL;
}

namespace
{
	int action_by_id(LPCSTR id)
	{
		for (int a = 0; a < eActCount; ++a)
			if (id && !_stricmp(id, ActionInfo(EEditorAction(a)).id))
				return a;
		return -1;
	}

	CUIDialogWnd* top_dialog()
	{
		CMainMenu* menu			= MainMenu();
		return menu && menu->IsActive() ? menu->MainInputReceiver() : NULL;
	}

	// The cursor is put on the centre of the window and a mouse move is delivered through the main
	// menu, as a real move is; the windows see it on their next update.
	void point_at(CUIWindow* w)
	{
		Frect r;
		w->GetAbsoluteRect		(r);
		const float x			= (r.x1 + r.x2) * 0.5f;
		const float y			= (r.y1 + r.y2) * 0.5f;
		GetUICursor()->SetPos	(x, y);
		MainMenu()->IR_OnMouseMove(0, 0);
		Msg						("%s options point %.0f %.0f", c_log_prefix, x, y);
	}

	// "tas_editor_options press button <window name>|point button <window name>|point row <action id> <slot>|mouse down|mouse up|
	// key <key name>|tab <index>|scroll <action id>|scroll group <title>": the test driver's
	// synthetic input of the options dialog, delivered through the main menu as real input is.
	class CCC_TasEdOptions : public IConsole_Command
	{
	public:
		CCC_TasEdOptions(LPCSTR N) : IConsole_Command(N) {}
		virtual void Execute(LPCSTR args)
		{
			string256 verb, a, b, c;
			verb[0] = a[0] = b[0] = c[0] = 0;
			sscanf						(args, "%255s %255s %255s %255s", verb, a, b, c);
			CUIDialogWnd* dialog		= top_dialog();
			CUIKeyBinding* page			= CUIKeyBinding::Current();
			bool ok						= false;
			if (!dialog)
				Msg						("%s error: options: the main menu is not shown", c_log_prefix);
			else if (!xr_strcmp(verb, "point") && !xr_strcmp(a, "button"))
			{
				CUIWindow* w			= dialog->FindChild(b);
				if (w)
				{
					point_at			(w);
					ok					= true;
				}
				else
					Msg					("%s error: options: no window '%s'", c_log_prefix, b);
			}
			else if (!xr_strcmp(verb, "press") && !xr_strcmp(a, "button"))
			{
				// The message a click on the button sends (CUIButton, CUIMMShniaga::OnBtnClick): the
				// dialog runs the button's callback.
				CUIWindow* w			= dialog->FindChild(b);
				if (w)
				{
					dialog->SendMessage	(w, BUTTON_CLICKED, NULL);
					ok					= true;
				}
				else
					Msg					("%s error: options: no window '%s'", c_log_prefix, b);
			}
			else if (!xr_strcmp(verb, "point") && !xr_strcmp(a, "row"))
			{
				CUIEditorKeyBind* row	= CUIEditorKeyBind::Find(action_by_id(b), atoi(c));
				if (row)
				{
					point_at			(row);
					ok					= true;
				}
				else
					Msg					("%s error: options: no row '%s %s'", c_log_prefix, b, c);
			}
			else if (!xr_strcmp(verb, "mouse") && (!xr_strcmp(a, "down") || !xr_strcmp(a, "up")))
			{
				if (!xr_strcmp(a, "down"))
					MainMenu()->IR_OnMousePress(0);
				else
					MainMenu()->IR_OnMouseRelease(0);
				ok						= true;
			}
			else if (!xr_strcmp(verb, "key"))
			{
				_keyboard* kb			= a[0] ? keyname_to_ptr(a) : NULL;
				if (kb)
				{
					MainMenu()->IR_OnKeyboardPress(kb->dik);
					// The press can close the dialog (Esc outside a capture): the release goes to what is shown then.
					if (MainMenu()->IsActive())
						MainMenu()->IR_OnKeyboardRelease(kb->dik);
					ok					= true;
				}
				else
					Msg					("%s error: options: unknown key '%s'", c_log_prefix, a);
			}
			else if (!xr_strcmp(verb, "tab"))
			{
				CUITabControl* tab		= smart_cast<CUITabControl*>(dialog->FindChild("tab"));
				// The tab control indexes its array unchecked (F2-M4): only the indices it has are handed on.
				const int index			= atoi(a);
				if (tab && (index < 0 || index >= tab->GetTabsCount()))
					Msg					("%s error: options: tabs are 0 to %d", c_log_prefix, tab->GetTabsCount() - 1);
				else if (tab)
				{
					tab->SetNewActiveTab(index);
					ok					= true;
				}
				else
					Msg					("%s error: options: the options dialog is not shown", c_log_prefix);
			}
			else if (!xr_strcmp(verb, "scroll"))
			{
				const bool group		= !xr_strcmp(a, "group");
				CUIEditorKeyBind* row	= group ? NULL : CUIEditorKeyBind::Find(action_by_id(a), 0);
				LPCSTR title			= group ? strstr(args, "group") + 5 : NULL;
				while (title && *title == ' ')
					++title;
				ok						= page && (group ? page->ScrollToGroup(title) : row && page->ScrollToRow(row->GetParent()));
				if (!ok)
					Msg					("%s error: options: cannot scroll to '%s'", c_log_prefix, group ? title : a);
			}
			else
				Msg						("%s error: usage tas_editor_options press button <name>|point button <name>|point row <action> <slot>|mouse down|mouse up|key <name>|tab <n>|scroll <action>|scroll group <title>", c_log_prefix);
			if (ok)
				Msg						("%s options %s done", c_log_prefix, verb);
			FlushLog					();
		}
		virtual void Info(TInfo& I) { strcpy(I, "press button <name>|point button <name>|point row <action> <slot>|mouse down|mouse up|key <name>|tab <n>|scroll <action>|scroll group <title>"); }
	};

	// "tas_editor_options_dump": the groups of the Controls page in the order of its rows, then every
	// editor key box: "[tas_editor] options key <action id> <slot> <key or -> editing=<0|1> changed=<0|1>".
	class CCC_TasEdOptionsDump : public IConsole_Command
	{
	public:
		CCC_TasEdOptionsDump(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; }
		virtual void Execute(LPCSTR args)
		{
			CUIKeyBinding* page			= CUIKeyBinding::Current();
			CUIDialogWnd* dialog		= top_dialog();
			CUITabControl* tab			= dialog ? smart_cast<CUITabControl*>(dialog->FindChild("tab")) : NULL;
			Msg							("%s options shown=%d tab=%d cursor=%d", c_log_prefix, page && dialog ? 1 : 0, tab ? tab->GetActiveIndex() : -1, GetUICursor()->IsVisible() ? 1 : 0);
			if (page)
				page->DumpGroups		();
			for (u32 i = 0; i < CUIEditorKeyBind::RowCount(); ++i)
			{
				CUIEditorKeyBind* row	= CUIEditorKeyBind::Row(i);
				Msg						("%s options key %s %d %s editing=%d changed=%d", c_log_prefix, ActionInfo(EEditorAction(row->Action())).id,
											row->Slot(), row->Key()[0] ? row->Key() : "-", row->Editing() ? 1 : 0, row->IsChanged() ? 1 : 0);
			}
			Msg							("%s options dump end", c_log_prefix);
			FlushLog					();
		}
	};
}

void UIEditorKeyBindRegisterConsoleCommands()
{
	CMD1(CCC_TasEdOptions,		"tas_editor_options");
	CMD1(CCC_TasEdOptionsDump,	"tas_editor_options_dump");
}
