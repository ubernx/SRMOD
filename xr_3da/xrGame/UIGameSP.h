#pragma once
#include "uigamecustom.h"
#include "ui/UIDialogWnd.h"
#include "../../xrNetServer/net_utils.h"
#include "game_graph_space.h"
#include "SRMChangeLevelPrompt.h"

class CUIInventoryWnd;
class CUITradeWnd;			
class CUIPdaWnd;			
class CUITalkWnd;			
class CUICarBodyWnd;
class CInventory;

class game_cl_Single;
class CChangeLevelWnd;
class CUIMessageBox;
class CInventoryBox;
class CInventoryOwner;

class CUIGameSP : public CUIGameCustom
{
private:
	game_cl_Single*		m_game;
	typedef CUIGameCustom inherited;
public:
	CUIGameSP									();
	virtual				~CUIGameSP				();

	virtual	void		reset_ui				();
	virtual	void		shedule_Update		(u32 dt);
	virtual void		SetClGame				(game_cl_GameState* g);
	virtual bool		IR_OnKeyboardPress		(int dik);
	virtual bool		IR_OnKeyboardRelease	(int dik);

	void				StartTalk				();
	void				StartCarBody			(CInventoryOwner* pOurInv, CInventoryOwner* pOthers);
	void				StartCarBody			(CInventoryOwner* pOurInv, CInventoryBox* pBox);
	virtual void		ReInitShownUI			();
	void				ChangeLevel				(GameGraph::_GRAPH_ID game_vert_id, u32 level_vert_id, Fvector pos, Fvector ang, Fvector pos2, Fvector ang2, bool b);

	CUIInventoryWnd*	InventoryMenu;
	CUIPdaWnd*			PdaMenu;
	CUITalkWnd*			TalkMenu;
	CUICarBodyWnd*		UICarBodyMenu;
	CChangeLevelWnd*	UIChangeLevelWnd;
};


class CChangeLevelWnd :public CUIDialogWnd
{
	CUIMessageBox*			m_messageBox;
	typedef CUIDialogWnd	inherited;
	void					OnCancel			();
	void					OnOk				();
public:
	GameGraph::_GRAPH_ID	m_game_vertex_id;
	u32						m_level_vertex_id;
	Fvector					m_position;
	Fvector					m_angles;
	Fvector					m_position_cancel;
	Fvector					m_angles_cancel;
	bool					m_b_position_cancel;

						CChangeLevelWnd				();
	virtual				~CChangeLevelWnd			()									{};
	virtual void		SendMessage					(CUIWindow *pWnd, s16 msg, void *pData);
	virtual bool		WorkInPause					()const {return true;}
	virtual void		Show						();
	virtual void		Hide						();
	virtual bool		OnKeyboard					(int dik, EUIMessages keyboard_action);
	// The replayer presses Yes (true) or No (false) through the box's own handlers. False when the box is not open.
	bool				TasAnswer					(bool yes);
};

// The game-state effects of opening or closing the change-level box without a window (the editor's worlds show
// none): the same pause, timer flag and actor effects as the window has. See UIGameSP.cpp.
void TasLevelChangeBoxEffects(bool open);
// The effects were applied by TasLevelChangeBoxEffects(true) and not yet closed.
bool TasLevelChangeMirrorOpen();

// The game-state effects of the main menu (Esc) without a window, for the editor's frozen runs (design
// 2026-11-25-tas-pulses-keep-prediction, 5). TasMainMenuMirror(true) does what CMainMenu::Activate(true) does to the game
// (MainMenu.cpp:131-186), (false) what Activate(false) undoes (:187-237). A second open or close does nothing.
void TasMainMenuMirror(bool open);
// The effects were applied by TasMainMenuMirror(true) and not yet closed.
bool TasMainMenuMirrorOpen();

// The loot window of a corpse (CUICarBodyWnd) without a window, for the editor's frozen runs (design
// 2026-12-01-tas-corpse-use-prediction, 1). TasLootMirror(true, id) opens it on the dead character id with the actor
// effects of the use that opens the live window (CActor::TasLootOpenEffects); TasLootMirror(false) closes it (the live
// close has no game effect). A second open or close does nothing. Opened only by the session's OnFrozenPulse, so it
// is open only in a frozen editor run; while it is open the level gives no key, click or mouse move to the actor
// (Level_input.cpp), as the window does as the main input receiver.
void TasLootMirror(bool open, u16 owner_id = u16(-1));
// Closes it, logging the cause ("use", "escape", "distance", "death", "gone", "reset", "live"). TasLootMirror(false)
// is TasLootMirrorClose("reset").
void TasLootMirrorClose(const char* by);
bool TasLootMirrorOpen();
u16  TasLootMirrorOwner();             // u16(-1) while closed
// The window's own per-frame check (CUICarBodyWnd::Update), run by CDialogHolder::OnFrame: closed when the corpse is
// gone, the actor is dead, or the two stand more than 3 m apart.
void TasLootMirrorUpdate();