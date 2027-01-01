#include "stdafx.h"
#include "uigamesp.h"
#include "actor.h"
#include "level.h"

#include "game_cl_Single.h"
#include "ui/UIPdaAux.h"
#include "xr_level_controller.h"
#include "actorcondition.h"
#include "../xr_ioconsole.h"
#include "object_broker.h"
#include "GameTaskManager.h"
#include "GameTask.h"

#include "ui/UIInventoryWnd.h"
#include "ui/UITradeWnd.h"
#include "ui/UIPdaWnd.h"
#include "ui/UITalkWnd.h"
#include "ui/UICarBodyWnd.h"
#include "ui/UIMessageBox.h"
#include "SRMChangeLevelPrompt.h"
#include "inventory.h"
#include "InventoryOwner.h"

CUIGameSP::CUIGameSP()
{
	m_game			= NULL;
	
	InventoryMenu	= xr_new<CUIInventoryWnd>	();
	PdaMenu			= xr_new<CUIPdaWnd>			();
	TalkMenu		= xr_new<CUITalkWnd>		();
	UICarBodyMenu	= xr_new<CUICarBodyWnd>		();
	UIChangeLevelWnd= xr_new<CChangeLevelWnd>		();
}

CUIGameSP::~CUIGameSP() 
{
	TasLevelChangeBoxEffects(false);
	TasMainMenuMirror(false);
	TasLootMirror(false);
	SetSRMChangeLevelPromptActive(FALSE);
	SetSRMChangeLevelTransitionPending(FALSE);

	delete_data(InventoryMenu);
	delete_data(PdaMenu);	
	delete_data(TalkMenu);
	delete_data(UICarBodyMenu);
	delete_data(UIChangeLevelWnd);
}

void CUIGameSP::shedule_Update(u32 dt)
{
	inherited::shedule_Update			(dt);
	CActor *pActor = smart_cast<CActor*>(Level().CurrentEntity());
	if(!pActor)							return;
	if(pActor->g_Alive())				return;

	{
		CUIDialogWnd* mir				= MainInputReceiver();
		if( mir			&&
				(	mir==InventoryMenu	||
					mir==PdaMenu		||
					mir==TalkMenu		||
					mir==UICarBodyMenu
				)
			)
		mir->GetHolder()->StartStopMenu			(mir,true);

	}
}

void CUIGameSP::SetClGame (game_cl_GameState* g)
{
	inherited::SetClGame				(g);
	m_game = smart_cast<game_cl_Single*>(g);
	R_ASSERT							(m_game);
}


bool CUIGameSP::IR_OnKeyboardPress(int dik) 
{
	if(inherited::IR_OnKeyboardPress(dik)) return true;

	if( Device.Paused()		) return false;

	CActor *pActor = smart_cast<CActor*>(Level().CurrentEntity());
	if(!pActor)								return false;
	if( pActor && !pActor->g_Alive() )		return false;

	switch ( get_binded_action(dik) )
	{
	case kINVENTORY: 
		if( !MainInputReceiver() || MainInputReceiver()==InventoryMenu){
			m_game->StartStopMenu(InventoryMenu,true);
			return true;
		}break;

	case kACTIVE_JOBS:
		if( !MainInputReceiver() || MainInputReceiver()==PdaMenu){
			PdaMenu->SetActiveSubdialog(eptQuests);
			m_game->StartStopMenu(PdaMenu,true);
			return true;
		}break;

	case kMAP:
		if( !MainInputReceiver() || MainInputReceiver()==PdaMenu){
			PdaMenu->SetActiveSubdialog(eptMap);
			m_game->StartStopMenu(PdaMenu,true);
			return true;
		}break;

	case kCONTACTS:
		if( !MainInputReceiver() || MainInputReceiver()==PdaMenu){
			PdaMenu->SetActiveSubdialog(eptContacts);
			m_game->StartStopMenu(PdaMenu,true);
			return true;
		}break;

	case kSCORES:
		{
			SDrawStaticStruct* ss	= AddCustomStatic("main_task", true);
			SGameTaskObjective* o	= pActor->GameTaskManager().ActiveObjective();
			if(!o)
				ss->m_static->SetTextST	("st_no_active_task");
			else
				ss->m_static->SetTextST	(*(o->description));

		}break;
	}
	return false;
}

bool CUIGameSP::IR_OnKeyboardRelease(int dik) 
{
	if(inherited::IR_OnKeyboardRelease(dik)) return true;

	if( is_binded(kSCORES, dik))
			RemoveCustomStatic		("main_task");

	return false;
}


void CUIGameSP::StartTalk()
{
	m_game->StartStopMenu(TalkMenu,true);
}

void CUIGameSP::StartCarBody(CInventoryOwner* pOurInv, CInventoryOwner* pOthers)
{
	if( MainInputReceiver() )		return;
	UICarBodyMenu->InitCarBody		(pOurInv,  pOthers);
	m_game->StartStopMenu			(UICarBodyMenu,true);
}
void CUIGameSP::StartCarBody(CInventoryOwner* pOurInv, CInventoryBox* pBox)
{
	if( MainInputReceiver() )		return;
	UICarBodyMenu->InitCarBody		(pOurInv,  pBox);
	m_game->StartStopMenu			(UICarBodyMenu,true);
}

void CUIGameSP::ReInitShownUI() 
{ 
	if (InventoryMenu->IsShown()) 
		InventoryMenu->InitInventory_delayed(); 
	else if(UICarBodyMenu->IsShown())
		UICarBodyMenu->UpdateLists_delayed();
	
};


extern ENGINE_API BOOL bShowPauseString;
void CUIGameSP::ChangeLevel				(GameGraph::_GRAPH_ID game_vert_id, u32 level_vert_id, Fvector pos, Fvector ang, Fvector pos2, Fvector ang2, bool b)
{
	if( !MainInputReceiver() || MainInputReceiver()!=UIChangeLevelWnd)
	{
		UIChangeLevelWnd->m_game_vertex_id		= game_vert_id;
		UIChangeLevelWnd->m_level_vertex_id		= level_vert_id;
		UIChangeLevelWnd->m_position			= pos;
		UIChangeLevelWnd->m_angles				= ang;
		UIChangeLevelWnd->m_position_cancel		= pos2;
		UIChangeLevelWnd->m_angles_cancel		= ang2;
		UIChangeLevelWnd->m_b_position_cancel	= b;
		m_game->StartStopMenu					(UIChangeLevelWnd,true);
	}
}

void CUIGameSP::reset_ui()
{
	inherited::reset_ui				();
	// An open mirror of the box or of the menu does not outlive the UI's reset (no warp: the level is going away).
	TasLevelChangeBoxEffects		(false);
	TasMainMenuMirror				(false);
	TasLootMirror					(false);
	SetSRMChangeLevelPromptActive(FALSE);
	SetSRMChangeLevelTransitionPending(FALSE);
	InventoryMenu->Reset			();
	PdaMenu->Reset					();
	TalkMenu->Reset					();
	UICarBodyMenu->Reset			();
	UIChangeLevelWnd->Reset			();
}

CChangeLevelWnd::CChangeLevelWnd		()
{
	m_messageBox			= xr_new<CUIMessageBox>();	m_messageBox->SetAutoDelete(true);
	AttachChild				(m_messageBox);
	m_messageBox->Init		("message_box_change_level");
	SetWndPos				(m_messageBox->GetWndPos());
	m_messageBox->SetWndPos	(0.0f,0.0f);
	SetWndSize				(m_messageBox->GetWndSize());
}
void CChangeLevelWnd::SendMessage(CUIWindow *pWnd, s16 msg, void *pData)
{
	if(pWnd==m_messageBox){
		if(msg==MESSAGE_BOX_YES_CLICKED){
			OnOk									();
		}else
		if(msg==MESSAGE_BOX_NO_CLICKED){
			OnCancel								();
		}
	}else
		inherited::SendMessage(pWnd, msg, pData);
}

// tas_editor/TasEdSession.cpp: true when an editor session exists; it took the request, which is not
// sent (spec F14).
bool TasEdSessionLevelChange(LPCSTR changer_name);

void CChangeLevelWnd::OnOk()
{
	if(TasEdSessionLevelChange("change level dialog"))
	{
		SetSRMChangeLevelTransitionPending(FALSE);
		Game().StartStopMenu				(this, true);
		return;
	}
	SetSRMChangeLevelTransitionPending(TRUE);
	Game().StartStopMenu					(this, true);
	NET_Packet								p;
	p.w_begin								(M_CHANGE_LEVEL);
	p.w										(&m_game_vertex_id,sizeof(m_game_vertex_id));
	p.w										(&m_level_vertex_id,sizeof(m_level_vertex_id));
	p.w_vec3								(m_position);
	p.w_vec3								(m_angles);

	Level().Send							(p,net_flags(TRUE));
}

void CChangeLevelWnd::OnCancel()
{
	SetSRMChangeLevelTransitionPending(FALSE);
	Game().StartStopMenu					(this, true);
	if(m_b_position_cancel){
		Actor()->MoveActor(m_position_cancel, m_angles_cancel);
	}
}

bool CChangeLevelWnd::OnKeyboard(int dik, EUIMessages keyboard_action)
{
	if(keyboard_action==WINDOW_KEY_PRESSED)
	{
		if(is_binded(kQUIT, dik) )
			OnCancel		();
		return true;
	}
	return inherited::OnKeyboard(dik, keyboard_action);
}

bool g_block_pause	= false;

// What opening and closing the change-level box does to the game, traced for the TAS editor's mirror (the
// editor's worlds show no window but must give the true run's ticks). CChangeLevelWnd::Show and Hide and the
// mirror use the two functions below, so the effects have one source.
//
// Opening (CUIGameSP::ChangeLevel -> CDialogHolder::StartMenu, UIDialogHolder.cpp:50):
//  - the SRM timer's prompt flag (here, SetSRMChangeLevelPromptActive), read by the speedrun timer snapshot
//    (SpeedrunTimer.cpp:988);
//  - g_block_pause: the pause key is ignored (Level_input.cpp:129);
//  - Device.Pause(TRUE, TRUE, TRUE): the pause manager pauses the timers and the sound emitters, and
//    Device.Paused() is true from this moment, so the rest of the touch tick skips the objects' UpdateCL
//    (xr_object_list.cpp:130), the weather update and the next scheduler pass (GamePersistent.cpp:395-399);
//    the physics step of the tick still runs (scrape 9). The next frame is a paused one unless the frame-top
//    hook closes the box first, which is what the replayer does (TASReplayerBeforeFrame);
//  - bShowPauseString: the "paused" caption is off (drawing only);
//  - the dialog holder (UIDialogHolder.cpp, DialogStartActorEffects): the actor's movement keys are cleared
//    (StopAnyMove), pickup mode is off and the zoom key is released; the window and the mirror share it.
// Only drawing and input routing are left out of the mirror: the dialog list, the main input receiver, the
// cursor, the crosshair flag and the game indicators; the replayer's input does not go through the receiver
// and a closed box restores them.
// Closing (OnCancel, UIGameSP.cpp:241): the transition flag is cleared, the prompt flag and g_block_pause
// are cleared, and Device.Pause(FALSE) unpauses; the holder's close has no other game effect.
// How the mirrored pause meets the editor: a pending answer lets the editor's tick loop run (TASLevelChangePending),
// because a paused frame is a hold frame (device.cpp, tas_editor_session_frame) that never reaches the frame-top
// hook; the live plan and, under the script's pause (CSession::ScriptPause), a frozen run answer with passing frames
// (design 2026-11-25-tas-pulses-keep-prediction, 4), which call the hook too. Code under tas_editor that reads
// Device.Paused(): the live plan (PlanLive, TasEdSessionTime.cpp), ScriptPauseNow (TasEdSession.cpp: used by the frozen
// plan, AfterTick, OnFrozenPulse and ReleaseProgramPause), and the two capture refusals (CkCapture, StateWorldCanCapture).
static void tas_box_show_effects()
{
	SetSRMChangeLevelPromptActive(TRUE);
	g_block_pause							= true;
	Device.Pause							(TRUE, TRUE, TRUE, "CChangeLevelWnd_show");
	bShowPauseString						= FALSE;
}

static void tas_box_hide_effects()
{
	SetSRMChangeLevelPromptActive(FALSE);
	g_block_pause							= false;
	Device.Pause							(FALSE, TRUE, TRUE, "CChangeLevelWnd_hide");
}

void CChangeLevelWnd::Show()
{
	tas_box_show_effects					();
}

void CChangeLevelWnd::Hide()
{
	tas_box_hide_effects					();
}

static bool s_tas_box_mirror_open = false;

void TasLevelChangeBoxEffects(bool open)
{
	if (open) {
		// The box does not open twice (CUIGameSP::ChangeLevel checks its own receiver): neither does the mirror.
		if (s_tas_box_mirror_open)
			return;
		s_tas_box_mirror_open				= true;
		tas_box_show_effects				();
		// CChangeLevelWnd keeps the CUIDialogWnd default, StopAnyMove() == true.
		DialogStartActorEffects				(true);
	} else {
		if (!s_tas_box_mirror_open)
			return;
		s_tas_box_mirror_open				= false;
		// As OnCancel does before the window closes.
		SetSRMChangeLevelTransitionPending	(FALSE);
		tas_box_hide_effects				();
	}
}

bool TasLevelChangeMirrorOpen()
{
	return s_tas_box_mirror_open;
}

// The main menu's effects on the game, without its window (MainMenu.cpp:131-237, CMainMenu::Activate). Opening:
// the sound is paused, the timer too unless the game was paused already, the "paused" caption is off, and the
// dialog holder's actor effects run (the menu is a dialog: StopAnyMove, pickup off, zoom key released). Closing
// undoes the pauses (the timer's only when the menu paused it) and restores the caption. Not mirrored: the level
// leaving seqFrame for the rest of the frame, the input capture, the menu's own keys and clicks.
static bool s_tas_menu_mirror_open	= false;
static bool s_tas_menu_was_paused	= false;
static BOOL s_tas_menu_pause_str	= FALSE;

void TasMainMenuMirror(bool open)
{
	if (open) {
		if (s_tas_menu_mirror_open)
			return;
		s_tas_menu_mirror_open				= true;
		Device.Pause						(TRUE, FALSE, TRUE, "tas_mm_activate1");
		s_tas_menu_was_paused				= !!Device.Paused();
		s_tas_menu_pause_str				= bShowPauseString;
		bShowPauseString					= FALSE;
		if (!s_tas_menu_was_paused)
			Device.Pause					(TRUE, TRUE, FALSE, "tas_mm_activate2");
		DialogStartActorEffects				(true);
	} else {
		if (!s_tas_menu_mirror_open)
			return;
		s_tas_menu_mirror_open				= false;
		if (!s_tas_menu_was_paused)
			Device.Pause					(FALSE, TRUE, FALSE, "tas_mm_deactivate1");
		bShowPauseString					= s_tas_menu_pause_str;
		Device.Pause						(FALSE, FALSE, TRUE, "tas_mm_deactivate2");
	}
}

bool TasMainMenuMirrorOpen()
{
	return s_tas_menu_mirror_open;
}

// The loot window of a corpse without its window (design 2026-12-01-tas-corpse-use-prediction, 1). The live use on a
// dead character under the crosshair (CActor::ActorUse) opens CUICarBodyWnd through CUIGameSP::StartCarBody; the
// frozen world must not open the real window (it sends the info "ui_car_body" to Lua, the dialog stack is in no
// checkpoint, and the editor shares the UI cursor), and items cannot move in the frozen world anyway. The mirror
// keeps the corpse's id; opening runs the actor effects of that use (CActor::TasLootOpenEffects); the window's input
// capture is mirrored in Level_input.cpp and its distance check in TasLootMirrorUpdate. Closing has no game effect.
// The session's tick, for the log lines (TasEdSession.cpp; -1 without a session).
int TasEdSessionRunTick();

static bool s_tas_loot_mirror_open	= false;
static u16	s_tas_loot_mirror_owner	= u16(-1);

void TasLootMirrorClose(const char* by)
{
	if (!s_tas_loot_mirror_open)
		return;
	s_tas_loot_mirror_open				= false;
	s_tas_loot_mirror_owner				= u16(-1);
	Msg									("[tas_editor] loot close tick=%d by=%s", TasEdSessionRunTick(), by);
}

void TasLootMirror(bool open, u16 owner_id)
{
	if (!open) {
		TasLootMirrorClose					("reset");
		return;
	}
	if (s_tas_loot_mirror_open)
		return;
	s_tas_loot_mirror_open				= true;
	s_tas_loot_mirror_owner				= owner_id;
	CObject* owner						= g_pGameLevel ? Level().Objects.net_Find(owner_id) : 0;
	CInventoryOwner* inv				= smart_cast<CInventoryOwner*>(owner);
	Msg									("[tas_editor] loot open tick=%d owner=%u name=%s items=%u", TasEdSessionRunTick(), (u32)owner_id,
										 owner ? *owner->cName() : "-", inv ? (u32)inv->inventory().m_all.size() : 0u);
	CActor* actor						= g_pGameLevel ? smart_cast<CActor*>(Level().CurrentViewEntity()) : 0;
	if (actor)
		actor->TasLootOpenEffects		();
}

bool TasLootMirrorOpen()
{
	return s_tas_loot_mirror_open;
}

u16 TasLootMirrorOwner()
{
	return s_tas_loot_mirror_owner;
}

// CUICarBodyWnd::Update (ui/UICarBodyWnd.cpp:310-313) closes the window when the actor and the corpse stand more than
// 3 m apart (their Position()s); CUIGameSP::shedule_Update closes it when the actor is dead. A corpse that is gone
// closes the mirror too (the window would hold a dangling owner).
void TasLootMirrorUpdate()
{
	if (!s_tas_loot_mirror_open)
		return;
	CObject* owner						= g_pGameLevel ? Level().Objects.net_Find(s_tas_loot_mirror_owner) : 0;
	if (!owner) {
		TasLootMirrorClose					("gone");
		return;
	}
	if (!g_actor || !g_actor->g_Alive()) {
		TasLootMirrorClose					("death");
		return;
	}
	if (g_actor->Position().distance_to(owner->Position()) > 3.0f)
		TasLootMirrorClose					("distance");
}

bool CChangeLevelWnd::TasAnswer(bool yes)
{
	if (!IsShown())
		return false;
	if (yes)
		OnOk								();
	else
		OnCancel							();
	return true;
}

