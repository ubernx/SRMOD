#include "stdafx.h"
#include <dinput.h>
#include "TasFrozenWindows.h"
#include "Level.h"
#include "HUDManager.h"
#include "UI.h"
#include "UIGameSP.h"
#include "UICursor.h"
#include "ui_base.h"
#include "UIDialogHolder.h"
#include "Actor.h"
#include "Inventory.h"
#include "InventoryOwner.h"
#include "inventory_item.h"
#include "Missile.h"
#include "Grenade.h"
#include "Bolt.h"
#include "eatable_item.h"
#include "ActorCondition.h"
#include "ai/stalker/ai_stalker.h"
#include "ui/UIDialogWnd.h"
#include "ui/UIWindow.h"
#include "ui/UIButton.h"
#include "ui/UICellItem.h"
#include "ui/UICarBodyWnd.h"
#include "alife_registry_wrappers.h"
#include "ai_space.h"
#include "script_space.h"
#include "script_engine.h"
#include "../TASEditorHost.h"
#include "../TASReplayer.h"
#include "../TASLockstep.h"
#include "../xr_input.h"
#include "xr_level_controller.h"
#include "tas_editor/TasEdWorld.h"

// See TasFrozenWindows.h (plan 2026-12-03-tas-loot-live-vs-true, A1, A4, A6). Productionised from the r5 real-window
// prototype (STRAT\work\realwnd\realwnd.patch, rw_ module of UIGameSP.cpp) without its diagnostic switch and log lines.

int		g_tas_editor_predict_loot	= 1;
int		g_tas_editor_predict_drops	= 1;
int		g_tas_editor_predict_reload	= 1;
int		g_tas_editor_predict_eat	= 1;
int		g_tas_editor_predict_grenades	= 1;
// Design 2026-12-08-tas-grenade-prediction, N1: tas_editor_predict_grenades as latched at the last freeze (false while live).
static bool	s_grenades_latched	= false;
u32		g_tas_frozen_parked_n		= 0;
bool	g_tas_frozen_events_pass	= false;
static u32	s_epoch					= 0;		// A3a: the frozen world's operations since its boot (TasFrozenEpoch)
// Drops (design 2026-12-05-tas-drop-prediction, D3, D5): the predicted drops between their request and the actor's reject
// (with the run tick of the request), and the parked drops (ids; g_tas_frozen_parked_n is their number).
struct SFwPendingDrop
{
	u16							id;
	int							tick;
	bool						logged;		// its "drop in flight" line was written (once per request)
	bool						destroys;	// a used-up item the game destroys live (TasFrozenDropRequestUsedUp: a reload's emptied box)
};
static xr_vector<SFwPendingDrop>	s_drop_pending;
static xr_vector<u16>				s_drop_parked;
// Design 2026-12-05-tas-reload-prediction, R5: the id of the predicted drop whose H_SetParent(0) runs now in the actor's
// reject (TasFrozenDropRejectingBegin/End), 0xffff for none.
static u16							s_drop_rejecting	= 0xffff;
static void fw_drops_clear(bool parked);

extern BOOL g_tas_radar_exo_loot;			// console_commands.cpp
int		TasEdSessionRunTick			();		// tas_editor/TasEdSession.cpp: the run's cursor (-1 without a session)

bool TasFrozenWindowsActive()
{
	return g_tas_world_frozen && g_tas_editor_session && g_tas_editor_predict_loot;
}

static CUIGameSP* fw_sp()
{
	if (!g_pGameLevel || !Level().pHUD || !HUD().GetUI())
		return 0;
	return smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame());
}

static bool fw_level_holder(CDialogHolder* holder)
{
	return fw_sp() && holder == static_cast<CDialogHolder*>(HUD().GetUI());
}

int TasFrozenWindowKind()
{
	CUIGameSP* sp					= fw_sp();
	if (!sp)
		return 0;
	CUIDialogWnd* mir				= HUD().GetUI()->MainInputReceiver();
	if (!mir)
		return 0;
	if (mir == (CUIDialogWnd*)sp->UICarBodyMenu)
		return 1;
	if (mir == (CUIDialogWnd*)sp->InventoryMenu)
		return 2;
	return 3;
}

bool TasFrozenWindowOpen()
{
	if (!TasFrozenWindowsActive())
		return false;
	const int kind					= TasFrozenWindowKind();
	return kind == 1 || kind == 2;
}

// ------------------------------------------------------------------------------------------------ the frozen game cursor
// Positions in CUICursor's raw units (-1..1). The frozen cursor starts where a fresh process starts: UI (512,384) = raw
// (0,0), hidden (UICursor.cpp).
static float	s_fz_x			= 0.f;
static float	s_fz_y			= 0.f;
static bool		s_fz_vis		= false;
static float	s_ed_x			= 0.f;		// the editor's cursor while the frozen one is swapped in
static float	s_ed_y			= 0.f;
static bool		s_ed_vis		= false;
// What CUICursor holds while not the editor's pointer: 0 the editor's pointer (nothing swapped in), 1 the frozen cursor, 2 the
// live cursor (part D1: the live world's game cursor of an editor session, kept in s_lv_* while it is not swapped in).
static int		s_swap			= 0;
static float	s_lv_x			= 0.f;
static float	s_lv_y			= 0.f;
static bool		s_lv_vis		= false;
static bool		s_lv_valid		= false;	// the editor's input is attached: the live cursor is kept apart
// The switch-0 double click (TasFrozenWindowPress): the last left press of a frozen tick, its dialog, the item of the cell
// under it (0xffff none) and the run's tick. Per checkpoint with the cursor.
static CUIDialogWnd*	s_db_dlg	= 0;
static u16		s_db_id			= 0xffff;
static int		s_db_tick		= -1;
static bool		s_silent		= false;	// a silent close runs: the windows' Hide sends no info
static string32	s_why			= "";		// the pulse a dispatched window may close by (the editor's loot close line)

static void fz_get(float& x, float& y, bool& vis)
{
	if (s_swap == 1 && GetUICursor())
	{
		Fvector2 p;					GetUICursor()->TasRawGet(p, vis);
		x							= p.x;
		y							= p.y;
		return;
	}
	x								= s_fz_x;
	y								= s_fz_y;
	vis								= s_fz_vis;
}

static void fz_set(float x, float y, bool vis)
{
	if (s_swap == 1 && GetUICursor())
	{
		Fvector2 p;					p.set(x, y);
		GetUICursor()->TasRawSet	(p, vis);
		return;
	}
	s_fz_x							= x;
	s_fz_y							= y;
	s_fz_vis						= vis;
}

void TasFrozenCursorSwapIn()
{
	if (s_swap == 2)
		TasFrozenCursorSwapOut		();
	if (s_swap || !TasFrozenWindowsActive() || !GetUICursor())
		return;
	Fvector2 p;						bool v;
	GetUICursor()->TasRawGet		(p, v);
	s_ed_x							= p.x;
	s_ed_y							= p.y;
	s_ed_vis						= v;
	p.set							(s_fz_x, s_fz_y);
	GetUICursor()->TasRawSet		(p, s_fz_vis);
	s_swap							= 1;
	g_tas_frozen_cursor				= TRUE;
}

void TasFrozenCursorSwapOut()
{
	if (!s_swap)
		return;
	if (GetUICursor())
	{
		Fvector2 p;					bool v;
		GetUICursor()->TasRawGet	(p, v);
		if (s_swap == 1)
		{
			s_fz_x					= p.x;
			s_fz_y					= p.y;
			s_fz_vis				= v;
		}
		else
		{
			s_lv_x					= p.x;
			s_lv_y					= p.y;
			s_lv_vis				= v;
		}
		p.set						(s_ed_x, s_ed_y);
		GetUICursor()->TasRawSet	(p, s_ed_vis);
	}
	s_swap							= 0;
	g_tas_frozen_cursor				= FALSE;
}

// D1: the live world's game cursor of a session. Taken from CUICursor at the first attach of the editor's input (before the
// editor shows its pointer); from then on CUICursor holds it only while swapped in (live frames), and the real mouse moves
// the editor's pointer alone.
void TasLiveCursorSessionBegin()
{
	if (s_swap)
		TasFrozenCursorSwapOut		();
	CUICursor* c					= GetUICursor();
	if (!c)
		return;
	Fvector2 p;						bool v;
	c->TasRawGet					(p, v);
	s_lv_x							= p.x;
	s_lv_y							= p.y;
	s_lv_vis						= v;
	s_lv_valid						= true;
}

// The detach: CUICursor gets the live cursor's position (the game's cursor goes on from where the game left it, not from
// the editor's pointer); its visibility is the detach's (TasEdInput.cpp InputDetach).
void TasLiveCursorSessionEnd()
{
	TasFrozenCursorSwapOut			();
	if (s_lv_valid && GetUICursor())
	{
		Fvector2 p;					bool v;
		GetUICursor()->TasRawGet	(p, v);
		p.set						(s_lv_x, s_lv_y);
		GetUICursor()->TasRawSet	(p, v);
	}
	s_lv_valid						= false;
}

void TasLiveCursorSwapIn()
{
	if (s_swap || !s_lv_valid || g_tas_world_frozen || !GetUICursor())
		return;
	Fvector2 p;						bool v;
	GetUICursor()->TasRawGet		(p, v);
	s_ed_x							= p.x;
	s_ed_y							= p.y;
	s_ed_vis						= v;
	p.set							(s_lv_x, s_lv_y);
	GetUICursor()->TasRawSet		(p, s_lv_vis);
	s_swap							= 2;
}

// The live world's game cursor position, wherever it is kept now (D2's reset): CUICursor while swapped in or outside a
// session, else the kept copy.
static void lv_set_pos(float x, float y)
{
	CUICursor* c					= GetUICursor();
	if (s_swap == 2 || !s_lv_valid)
	{
		if (!c)
			return;
		Fvector2 p;					bool v;
		c->TasRawGet				(p, v);
		p.set						(x, y);
		c->TasRawSet				(p, v);
		return;
	}
	s_lv_x							= x;
	s_lv_y							= y;
}

// The real mouse moves the editor's pointer, also while the frozen or the live cursor is swapped in (the input is polled
// inside the ticks' FrameMove).
bool TasFrozenCursorEditorMoveBy(float dx, float dy)
{
	if (!s_swap || !GetUICursor())
		return false;
	const float sens				= GetUICursor()->GetSensitivity();
	s_ed_x							+= sens * dx / float(Device.dwWidth);
	s_ed_y							+= sens * dy / float(Device.dwHeight);
	clamp							(s_ed_x, -1.f, 1.f);
	clamp							(s_ed_y, -1.f, 1.f);
	return true;
}

bool TasFrozenCursorEditorSetPos(float ux, float uy)
{
	if (!s_swap)
		return false;
	s_ed_x							= 2.0f * ux / UI_BASE_WIDTH - 1.0f;
	s_ed_y							= 2.0f * uy / UI_BASE_HEIGHT - 1.0f;
	clamp							(s_ed_x, -1.f, 1.f);
	clamp							(s_ed_y, -1.f, 1.f);
	return true;
}

bool TasFrozenCursorEditorVisible(bool& vis)
{
	if (!s_swap)
		return false;
	vis								= s_ed_vis;
	return true;
}

bool TasFrozenCursorEditorGetPos(float& ux, float& uy)
{
	if (!s_swap)
		return false;
	ux								= (s_ed_x + 1.0f) * UI_BASE_WIDTH / 2.0f;
	uy								= (s_ed_y + 1.0f) * UI_BASE_HEIGHT / 2.0f;
	return true;
}

// ------------------------------------------------------------------------------------------------ the windows' state
// What the game dialogs' windows keep between openings: the hover flag, the last press time, a button's state and click
// flag, the mouse and keyboard capturers. Saved and put back by window; item cells (made and deleted with the lists) and
// their children are left out of save and load, and reset in a fresh world.
struct SFwWinState { CUIWindow* w; CUIWindow* cap; CUIWindow* ocap; CUIWindow* kcap; u32 click; u8 over; u8 bstate; u8 bclicked; };
DEFINE_VECTOR	(SFwWinState, FwWinVec, FwWinVecIt);
DEFINE_VECTOR	(CUIWindow*, FwWinPtrVec, FwWinPtrVecIt);

struct SFwWinAccess : public CUIWindow
{
	static void get(CUIWindow* w, SFwWinState& s)
	{
		SFwWinAccess* a				= static_cast<SFwWinAccess*>(w);
		s.click						= a->m_dwLastClickTime;
		s.over						= a->m_bCursorOverWindow ? 1 : 0;
		s.cap						= a->m_pMouseCapturer;
		s.ocap						= a->m_pOrignMouseCapturer;
		s.kcap						= a->m_pKeyboardCapturer;
	}
	static void set(CUIWindow* w, const SFwWinState& s)
	{
		SFwWinAccess* a				= static_cast<SFwWinAccess*>(w);
		a->m_dwLastClickTime		= s.click;
		a->m_bCursorOverWindow		= !!s.over;
		a->m_pMouseCapturer			= s.cap;
		a->m_pOrignMouseCapturer	= s.ocap;
		a->m_pKeyboardCapturer		= s.kcap;
	}
	static void set_click(CUIWindow* w, u32 t)
	{
		static_cast<SFwWinAccess*>(w)->m_dwLastClickTime	= t;
	}
};

struct SFwBtnAccess : public CUIButton
{
	static bool& clicked(CUIButton* b)	{ return static_cast<SFwBtnAccess*>(b)->m_bButtonClicked; }
};

struct SFwCarBodyAccess : public CUICarBodyWnd
{
	static CInventoryOwner* others(CUICarBodyWnd* w)	{ return static_cast<SFwCarBodyAccess*>(w)->m_pOthersObject; }
};

static void fw_all_windows(CUIWindow* w, FwWinPtrVec& out)
{
	if (!w)
		return;
	out.push_back					(w);
	CUIWindow::WINDOW_LIST& l		= w->GetChildWndList();
	for (CUIWindow::WINDOW_LIST_it it = l.begin(); it != l.end(); ++it)
		fw_all_windows				(*it, out);
}

// mode 0 save, 1 load, 2 fresh. load: a saved capturer is put back only when it is a window of the dialogs now (a level
// load makes the dialogs anew: a capturer of the old ones would dangle).
static void fw_walk(CUIWindow* w, FwWinVec& v, const FwWinPtrVec* known, int mode, u32& hits)
{
	if (!w)
		return;
	if (mode != 2 && smart_cast<CUICellItem*>(w))
		return;
	CUIButton* b					= smart_cast<CUIButton*>(w);
	if (mode == 0)
	{
		SFwWinState s;				SFwWinAccess::get(w, s);
		s.w							= w;
		s.bstate					= b ? (u8)b->GetButtonsState() : 0;
		s.bclicked					= b && SFwBtnAccess::clicked(b) ? 1 : 0;
		v.push_back					(s);
	}
	else if (mode == 1)
	{
		for (u32 k = 0; k < v.size(); ++k)
		{
			if (v[k].w != w)
				continue;
			SFwWinState s			= v[k];
			if (s.cap && !std::binary_search(known->begin(), known->end(), s.cap))		s.cap = 0;
			if (s.ocap && !std::binary_search(known->begin(), known->end(), s.ocap))	s.ocap = 0;
			if (s.kcap && !std::binary_search(known->begin(), known->end(), s.kcap))	s.kcap = 0;
			SFwWinAccess::set		(w, s);
			if (b)
			{
				b->SetButtonMode	((CUIButton::E_BUTTON_STATE)s.bstate);
				SFwBtnAccess::clicked(b)	= !!s.bclicked;
			}
			++hits;
			break;
		}
	}
	else
	{
		SFwWinState s;				ZeroMemory(&s, sizeof(s));
		SFwWinAccess::set			(w, s);
		if (b)
		{
			b->SetButtonMode		(CUIButton::BUTTON_NORMAL);
			SFwBtnAccess::clicked(b)	= false;
		}
	}
	CUIWindow::WINDOW_LIST& l		= w->GetChildWndList();
	for (CUIWindow::WINDOW_LIST_it it = l.begin(); it != l.end(); ++it)
		fw_walk						(*it, v, known, mode, hits);
}

// The game dialogs of the level's UI. Load: TRUE when at least one saved window was found (FALSE: nothing was put back).
static bool fw_all(FwWinVec& v, int mode)
{
	CUIGameSP* sp					= fw_sp();
	if (!sp)
		return false;
	CUIWindow* roots[4]				= { (CUIWindow*)sp->UICarBodyMenu, (CUIWindow*)sp->InventoryMenu, (CUIWindow*)sp->PdaMenu,
										(CUIWindow*)sp->TalkMenu };
	FwWinPtrVec known;
	if (mode == 1)
	{
		for (u32 r = 0; r < 4; ++r)
			fw_all_windows			(roots[r], known);
		std::sort					(known.begin(), known.end());
	}
	u32 hits						= 0;
	for (u32 r = 0; r < 4; ++r)
		fw_walk						(roots[r], v, &known, mode, hits);
	return mode != 1 || hits != 0;
}

struct SFwCheckpoint { float x, y; bool vis; bool written; CUIDialogWnd* db_dlg; u16 db_id; int db_tick; FwWinVec windows; };
DEFINE_MAP		(u32, SFwCheckpoint, FwCkMap, FwCkMapIt);
static FwCkMap		s_ck;
static FwWinVec		s_live_windows;
static bool			s_live_valid	= false;

static void fw_fresh()
{
	fz_set							(0.f, 0.f, false);
	FwWinVec none;
	fw_all							(none, 2);
	// No cursorX/cursorY has run and no press was made (part D's switch-0 notices).
	g_tas_cursor_written			= FALSE;
	s_db_dlg						= 0;
	s_db_id							= 0xffff;
	s_db_tick						= -1;
}

// A4: the tas_radar_exo_loot set on the frozen corpse. Live applies it at the corpse's first scheduled update
// (CAI_Stalker::tas_exo_loot_first_update), which a frozen tick never runs.
static void fw_exo_loot()
{
	if (!g_tas_radar_exo_loot || !g_pGameLevel)
		return;
	CAI_Stalker* corpse				= smart_cast<CAI_Stalker*>(Level().Objects.FindObjectByName("rad_stalker_dead"));
	if (corpse)
		corpse->tas_exo_loot_frozen	();
}

void TasFrozenWindowsWorld(bool frozen)
{
	if (!frozen)
	{
		s_grenades_latched			= false;
		TasFrozenCursorSwapOut		();
		if (s_live_valid)
		{
			fw_all					(s_live_windows, 1);
			s_live_valid			= false;
			s_live_windows.clear	();
		}
		// D1: the rest of the frame runs the live world with its own game cursor.
		TasLiveCursorSwapIn			();
		return;
	}
	// D1: the live cursor leaves CUICursor before the frozen world takes it (or, with the switch off, the editor's pointer).
	if (s_swap == 2)
		TasFrozenCursorSwapOut		();
	// N1 (design 2026-12-08-tas-grenade-prediction): the grenade switch is latched here, before the early return below, so a
	// freeze with tas_editor_predict_loot 0 leaves no stale latch behind; the log line names what acts (the latch and the two
	// switches TasFrozenGrenadesActive needs besides).
	s_grenades_latched				= g_tas_editor_predict_grenades != 0;
	Msg								("[tas_editor] grenades predicted=%d (tas_editor_predict_grenades)",
										(s_grenades_latched && g_tas_editor_predict_loot && g_tas_editor_predict_drops) ? 1 : 0);
	if (!TasFrozenWindowsActive())
		return;
	// A world turning frozen at a takeover (boot, reboot, the advance's freeze) starts as a fresh process starts; the live
	// windows' state is kept for the unfreeze (the prediction must not leave hover flags or frozen-clock press times in
	// the windows a live run then uses).
	if (!s_live_valid)
	{
		s_live_windows.clear		();
		s_live_valid				= fw_all(s_live_windows, 0);
	}
	fw_fresh						();
	s_why[0]						= 0;
	TasFrozenCursorSwapIn			();
	fw_exo_loot						();
}

void TasFrozenWindowsAdvance()
{
	if (!TasFrozenWindowsActive() || s_swap != 1)
		return;
	// The frozen cursor goes on from the live world's game cursor (D1: the live cursor; without the editor's input the
	// shared one, which the swap kept as the editor's).
	if (s_lv_valid)
		fz_set						(s_lv_x, s_lv_y, s_lv_vis);
	else
		fz_set						(s_ed_x, s_ed_y, s_ed_vis);
	// D2 armed and not yet done (the live part opened no window and wrote no cursor): the true run does the reset before
	// the first window, so the frozen part goes on from UI 512,384 (the windows are fresh at the takeover already).
	if (TasUiIsolationArmed())
	{
		float x, y;					bool vis;
		fz_get						(x, y, vis);
		fz_set						(0.f, 0.f, vis);
	}
	// The live part ran the program on that cursor: no leftover notice after it, and no press pairs with one before it.
	g_tas_cursor_written			= TRUE;
	s_db_dlg						= 0;
	s_db_id							= 0xffff;
	s_db_tick						= -1;
}

void TasFrozenWindowsCkCapture(u32 tick)
{
	if (!TasFrozenWindowsActive())
		return;
	SFwCheckpoint& c				= s_ck[tick];
	fz_get							(c.x, c.y, c.vis);
	c.written						= !!g_tas_cursor_written;
	c.db_dlg						= s_db_dlg;
	c.db_id							= s_db_id;
	c.db_tick						= s_db_tick;
	c.windows.clear					();
	fw_all							(c.windows, 0);
}

void TasFrozenWindowsCkRestore(u32 tick)
{
	if (!TasFrozenWindowsActive())
		return;
	FwCkMapIt it					= s_ck.find(tick);
	if (it == s_ck.end())
	{
		fw_fresh					();
		return;
	}
	fz_set							(it->second.x, it->second.y, it->second.vis);
	g_tas_cursor_written			= it->second.written ? TRUE : FALSE;
	s_db_dlg						= it->second.db_dlg;
	s_db_id							= it->second.db_id;
	s_db_tick						= it->second.db_tick;
	if (!fw_all(it->second.windows, 1))
	{
		FwWinVec none;
		fw_all						(none, 2);
	}
}

void TasFrozenWindowsSilentClose(LPCSTR why)
{
	if (!TasFrozenWindowsActive() || !fw_sp())
		return;
	for (int guard = 0; guard < 8; ++guard)
	{
		const int kind				= TasFrozenWindowKind();
		if (kind != 1 && kind != 2)
			break;
		CUIDialogWnd* mir			= HUD().GetUI()->MainInputReceiver();
		if (!mir->IsShown() || !mir->GetHolder())
			break;
		strcpy_s					(s_why, sizeof(s_why), why);
		s_silent					= true;
		mir->GetHolder()->StartStopMenu(mir, true);
		s_silent					= false;
	}
	float x, y;						bool v;
	fz_get							(x, y, v);
	fz_set							(x, y, false);
	s_why[0]						= 0;
}

void TasFrozenWindowsWhy(LPCSTR why)
{
	strcpy_s						(s_why, sizeof(s_why), why ? why : "");
}

void TasFrozenWindowsSessionEnd()
{
	TasFrozenCursorSwapOut			();
	s_ck.clear						();
	s_live_windows.clear			();
	s_live_valid					= false;
	s_why[0]						= 0;
	s_fz_x = s_fz_y					= 0.f;
	s_fz_vis						= false;
	s_epoch							= 0;
	fw_drops_clear					(true);
	s_db_dlg						= 0;
	s_db_id							= 0xffff;
	s_db_tick						= -1;
}

// ------------------------------------------------------------------------------------------------ the game's sites
bool TasFrozenHolderFrame(CDialogHolder* holder)
{
	if (!TasFrozenWindowsActive() || !fw_level_holder(holder))
		return true;
	// The pulses of this tick's cells ran before this slot: a close from now on (the window's own Update) is no pulse's.
	s_why[0]						= 0;
	return !g_tas_editor_hold;
}

// ------------------------------------------------------------------------------------------------ A5: the death drop
// A dead stalker's vanilla death drop (death_manager.script drop_manager:create_release_item) runs at its binder's first
// update after every load that does not hold it: no client data (the binder was not loaded) or binder data with
// dropped=false. Live it releases items and creates random ones; a frozen tick runs no binder update, so the prediction
// loots the save's items. Such a loot is not predicted (A5): bit 25 "deathdrop|<corpse>". The tas_radar_exo_loot corpse is
// exempt while the switch is 1: its set is fixed in every world. The binder's fields are read by a small Lua function
// (compiled once per Lua state, kept in the registry), read only.
static const char* const	c_drop_reader_key	= "tased_drop_reader";
static const char* const	c_drop_reader		=
	"return function(id)\n"
	"  local o = level.object_by_id(id)\n"
	"  local b = o and o:binded_object()\n"
	"  local dm = b and b.death_manager\n"
	"  return b ~= nil, dm ~= nil, b ~= nil and b.loaded == true, dm ~= nil and dm.dropped == true\n"
	"end\n";

// FALSE when the reader failed; binder, manager, loaded, dropped as the binder holds them now.
static bool fw_read_drop(u16 id, bool& binder, bool& manager, bool& loaded, bool& dropped)
{
	binder = manager = loaded = dropped = false;
	lua_State* L					= ai().script_engine().lua();
	if (!L)
		return false;
	const int top					= lua_gettop(L);
	lua_getfield					(L, LUA_REGISTRYINDEX, c_drop_reader_key);
	if (!lua_isfunction(L, -1))
	{
		lua_pop						(L, 1);
		if (0 != luaL_loadbuffer(L, c_drop_reader, xr_strlen(c_drop_reader), "@tased_drop_reader") || 0 != lua_pcall(L, 0, 1, 0) || !lua_isfunction(L, -1))
		{
			Msg						("[tas_editor] death drop reader failed (compile): %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "-");
			lua_settop				(L, top);
			return false;
		}
		lua_pushvalue				(L, -1);
		lua_setfield				(L, LUA_REGISTRYINDEX, c_drop_reader_key);
	}
	lua_pushnumber					(L, (lua_Number)id);
	if (0 != lua_pcall(L, 1, 4, 0))
	{
		Msg							("[tas_editor] death drop reader failed (call): %s", lua_isstring(L, -1) ? lua_tostring(L, -1) : "-");
		lua_settop					(L, top);
		return false;
	}
	binder							= !!lua_toboolean(L, top + 1);
	manager							= !!lua_toboolean(L, top + 2);
	loaded							= !!lua_toboolean(L, top + 3);
	dropped							= !!lua_toboolean(L, top + 4);
	lua_settop						(L, top);
	return true;
}

static void fw_death_drop_notice(CGameObject* owner)
{
	CAI_Stalker* stalker			= smart_cast<CAI_Stalker*>(owner);
	if (!stalker || stalker->g_Alive() || !g_pGameLevel)
		return;
	if (g_tas_radar_exo_loot && !xr_strcmp(*stalker->cName(), "rad_stalker_dead") && !xr_strcmp(*Level().name(), "l10_radar"))
		return;
	bool binder, manager, loaded, dropped;
	if (!fw_read_drop(stalker->ID(), binder, manager, loaded, dropped))
		return;
	Msg								("[tas_editor] death drop of %s: binder=%d manager=%d loaded=%d dropped=%d", *stalker->cName(), binder ? 1 : 0,
									 manager ? 1 : 0, loaded ? 1 : 0, dropped ? 1 : 0);
	if (manager && (!loaded || !dropped))
		TasEdWorldNotPredicted		("deathdrop", *stalker->cName());
}

// The editor's loot lines for the real window, in the format of the mirror's (UIGameSP.cpp TasLootMirror), so that the
// session's logs read the same with both switch values.
void TasFrozenDialogEvent(CDialogHolder* holder, CUIDialogWnd* dlg, bool open)
{
	if (!TasFrozenWindowsActive() || !fw_level_holder(holder))
		return;
	CUIGameSP* sp					= fw_sp();
	if (dlg != (CUIDialogWnd*)sp->UICarBodyMenu)
		return;
	if (open)
	{
		CInventoryOwner* inv		= SFwCarBodyAccess::others(sp->UICarBodyMenu);
		CGameObject* owner			= inv ? smart_cast<CGameObject*>(inv) : 0;
		Msg							("[tas_editor] loot open tick=%d owner=%u name=%s items=%u", TasEdSessionRunTick(), owner ? (u32)owner->ID() : 65535u,
									 owner ? *owner->cName() : "-", inv ? (u32)inv->inventory().m_all.size() : 0u);
		fw_death_drop_notice		(owner);
		return;
	}
	Msg								("[tas_editor] loot close tick=%d by=%s", TasEdSessionRunTick(), s_why[0] ? s_why : "window");
}

bool TasFrozenInfoSkip()
{
	const bool skip					= TasFrozenWindowsActive() || (s_silent && g_tas_editor_session);
	if (skip && g_tas_world_frozen)
		TasEdWorldCountLua			(eTasLuaItems);
	return skip;
}

bool TasFrozenCarBodyInfoSkip(u16 other_id)
{
	if (!TasFrozenWindowsActive())
		return false;
	TasEdWorldCountLua				(eTasLuaItems);
	// A5: live sends the corpse's known infos to the actor (GE_INFO_TRANSFER; their info scripts run). An info the actor
	// does not hold yet is a change the prediction does not make: bit 25 "info|<corpse>". Read only (objects_ptr).
	CInfoPortionWrapper				known;
	known.registry().init			(other_id);
	const KNOWN_INFO_VECTOR* infos	= known.registry().objects_ptr();
	u32 fresh						= 0;
	if (infos && g_actor)
		for (KNOWN_INFO_VECTOR::const_iterator it = infos->begin(); it != infos->end(); ++it)
			if (!g_actor->HasInfo((*it).info_id))
				++fresh;
	if (fresh)
	{
		CObject* corpse				= g_pGameLevel ? Level().Objects.net_Find(other_id) : 0;
		Msg							("[tas_editor] info transfer of %s: %u infos, %u new to the actor", corpse ? *corpse->cName() : "-",
									 infos ? (u32)infos->size() : 0u, fresh);
		TasEdWorldNotPredicted		("info", corpse ? *corpse->cName() : "?");
	}
	return true;
}

bool TasFrozenRefuse(LPCSTR what, CInventoryItem* item)
{
	if (!TasFrozenWindowsActive())
		return false;
	// A5 (plan step S6): named by the operation and the item (bit 25).
	TasEdWorldNotPredicted			(what, item ? *item->object().cNameSect() : "?");
	return true;
}

void TasFrozenCellMade(CUIWindow* cell)
{
	// A frozen tick, or a running program with tas_replayer_ui_isolation (D3): the cell's press time is set, never left to
	// the allocation (the tick clock would compare against it). Otherwise the vanilla constructor's value stays.
	if (!cell || !(TasFrozenWindowsActive() || TasUiIsolationActive()))
		return;
	FwWinPtrVec all;
	fw_all_windows					(cell, all);
	for (u32 i = 0; i < all.size(); ++i)
		SFwWinAccess::set_click		(all[i], 0);
}

bool TasFrozenLShift()
{
	if (TasFrozenWindowsActive() || TasRealInputHidden())
		return false;
	return !!Level().IR_GetKeyState(DIK_LSHIFT);
}

bool TasFrozenUiMuted()
{
	return TasFrozenWindowsActive();
}

// ------------------------------------------------------------------------------------------------ A2 and A3a (plan step S4)
// The loot window's transfer (move_item: the container's reject, then the actor's take) runs in a frozen tick as live: the
// server's frozen foreign-event filter lets its two events pass, the container drops the item (CPhysicsShellHolder's
// activation side steps with the vanilla contact rules) and the actor takes it in the same frame's events. The epoch counts
// each operation; nothing here writes a log line (the event log's transfer, ownership and place lines print in frozen ticks
// as in the live game).
bool TasFrozenTransferBegin()
{
	if (!TasFrozenWindowsActive())
		return false;
	s_epoch							+= 2;
	if (g_tas_frozen_events_pass)
		return false;
	g_tas_frozen_events_pass		= true;
	return true;
}

void TasFrozenTransferEnd(bool began)
{
	if (began)
		g_tas_frozen_events_pass	= false;
}

void TasFrozenPlaceOp()
{
	if (TasFrozenWindowsActive())
		++s_epoch;
}

u32 TasFrozenEpoch()
{
	return s_epoch;
}

void TasFrozenEpochSet(u32 epoch)
{
	s_epoch							= epoch;
	// No checkpoint holds a pending drop (StateWorldCanCapture), and a boot's world has run no drop. A restore keeps the
	// parked drops: it is direct only into a world of the same epoch, which ran the same drops (A3a).
	fw_drops_clear					(epoch == 0);
}

// ------------------------------------------------------------------------------------------------ drops (design 2026-12-05-tas-drop-prediction)
// The actor's drop in a frozen tick with tas_editor_predict_drops 1 runs the game's own chain (D2): GEG_PLAYER_ITEMDROP or
// g_PerformDrop -> Fdrop -> CInventory::Update -> GE_OWNERSHIP_REJECT -> CActor::OnEvent's reject -> inventory().Drop,
// the tas_ignore_item_collision stamp, H_SetParent(0) (the item's shell and its activation side steps, run as live),
// SelectBestWeapon. So items, slots, active slot and weight equal live. The item is then parked (D3): where it falls is
// not predicted. Each drop counts two epoch operations (D5): a restore never crosses it.
static void fw_drops_clear(bool parked)
{
	s_drop_pending.clear			();
	s_drop_rejecting				= 0xffff;
	if (!parked)
		return;
	s_drop_parked.clear				();
	g_tas_frozen_parked_n			= 0;
}

static LPCSTR fw_drop_name(u16 id)
{
	CObject* object					= g_pGameLevel ? Level().Objects.net_Find(id) : 0;
	return object ? *object->cNameSect() : "-";
}

bool TasFrozenDropsActive()
{
	return TasFrozenWindowsActive() && g_tas_editor_predict_drops;
}

bool TasFrozenReloadActive()
{
	// Design 2026-12-05-tas-reload-prediction, R1: a reload's emptied box goes through the drop chain, so the reload
	// needs the drops.
	return TasFrozenDropsActive() && g_tas_editor_predict_reload;
}

// ------------------------------------------------------------------------------------------------ eats (design 2026-12-07-tas-eat-prediction)
// The actor's medkit and bandage keys (CActor::IR_OnKeyboardPress kUSE_MEDKIT / kUSE_BANDAGE, on foot or forwarded by the
// inventory window) run the game's own CInventory::Eat in a frozen tick (M3): CEatableItem::UseBy queues the condition
// deltas (health, power, satiety, radiation; ChangeBleeding heals the wounds at once; the max power), which the actor's
// CActorCondition update applies on the same tick as live, and uses a portion. The actor's eUseObject callback is not
// entered in a frozen tick (counted, eTasLuaItems); live no script sets it on the actor (bind_stalker.script; the
// use_object callbacks of xr_motivator and the physics binders are the NPCs' and the objects' own), so nothing is lost.
// The used-up item's reject calls CInventoryOwner::OnItemDrop, whose on_item_drop callback (bind_stalker: level_tasks.proceed)
// is counted, not called, as for every predicted drop and the reload's box: the infos it checks are given at the take.
// An emptied item is Drop()ped as live and goes through the drop chain as a used-up predicted drop (the reject keeps it:
// CEatableItem::OnH_A_Independent skips DestroyObject while TasFrozenDropRejecting), so items, slots, weight and the
// inventory hash equal live. Each eat is one epoch operation: no checkpoint holds the portion count, and a restore
// before the eat reboots (the epoch rule), which brings the item back.
static float	s_eat_health		= 0.f;	// the actor's health and stamina before the eat (TasFrozenEatBegin)
static float	s_eat_power			= 0.f;

bool TasFrozenEatActive()
{
	// M1: an emptied item goes through the drop chain, so the eat needs the drops.
	return TasFrozenDropsActive() && g_tas_editor_predict_eat;
}

// ------------------------------------------------------------------------------------------------ grenades (design 2026-12-08-tas-grenade-prediction)
bool TasFrozenGrenadesActive()
{
	// N1: a thrown grenade leaves the inventory through the drop chain, so the grenades need the drops.
	return TasFrozenDropsActive() && s_grenades_latched;
}

bool TasFrozenEatBegin(CInventoryItem* item)
{
	if (!TasFrozenEatActive())
	{
		// Unreachable from the pulses with the switch 0 (FrozenPulseRule and OnFrozenPulse do not dispatch them); any other
		// way into an eat in a frozen tick is refused here, so the frozen world never destroys an object.
		TasEdWorldNotPredicted		("eat", item ? *item->object().cNameSect() : "?");
		return true;
	}
	s_eat_health					= g_actor ? g_actor->conditions().GetHealth() : 0.f;
	s_eat_power						= g_actor ? g_actor->conditions().GetPower() : 0.f;
	return false;
}

void TasFrozenEatEnd(CInventoryItem* item, bool used_up)
{
	if (!item || !g_actor)
		return;
	TasFrozenDropOp					();
	// The eat's deterministic deltas, as CEatableItem::Load reads them; ChangeHealth drops a negative one when the actor
	// cannot be harmed. The values after are the eat's own effect (the condition update of the tick adds its regeneration).
	CActorCondition& c				= g_actor->conditions();
	LPCSTR section					= *item->object().cNameSect();
	float dh						= pSettings->r_float(section, "eat_health");
	const float dp					= pSettings->r_float(section, "eat_power");
	if (dh < 0.f && !c.CanBeHarmed())
		dh							= 0.f;
	const float h_max				= c.GetMaxHealth();
	const float p_max				= c.GetMaxPower();
	const float h_after				= _max(0.f, _min(h_max, s_eat_health + dh));
	const float p_after				= _max(0.f, _min(p_max, s_eat_power + dp));
	CEatableItem* eatable			= smart_cast<CEatableItem*>(item);
	Msg								("[tas_editor] eat tick=%d item=%s id=%u health %.6f -> %.6f power %.6f -> %.6f (portions left %d)",
									 TasEdSessionRunTick(), section, (u32)item->object().ID(), s_eat_health, h_after, s_eat_power, p_after,
									 eatable ? eatable->PortionsNum() : -1);
	// M4: the electra band moves with the deltas.
	TasEdWorldZoneBandEat			(s_eat_health, dh, h_max, s_eat_power, dp, p_max);
	if (used_up)
		TasFrozenDropRequestUsedUp	(item);
}

bool TasFrozenDropRefuse(CInventoryItem* item)
{
	if (!TasFrozenWindowsActive())
		return false;
	if (!g_tas_editor_predict_drops)
		return TasFrozenRefuse		("drop", item);
	// D6: the drops whose item the game destroys stay unpredicted: the frozen world destroys no object. !Useful(): an empty
	// ammo box (CWeaponAmmo::OnH_B_Independent: DestroyObject), a used-up eatable (CEatableItem::OnH_A_Independent); the
	// bolt (Useful() false, and outside ALife); a missile without destroy time (CMissile::OnH_B_Independent:
	// DestroyObject); a spent grenade (CGrenade::Useful is not the virtual const Useful, so it is asked here). A grenade
	// dropped without a throw keeps its destroy time 0xffffffff and is predicted, unless the frozen world has thrown a
	// grenade of its section: its objects then stand in for grenades live has used up (CGrenade::State, MS_HIDDEN; the
	// spent last one stays in its slot), so the object it drops may be one live no longer has.
	bool destroys					= !item || !item->Useful() || smart_cast<CBolt*>(item);
	// Design 2026-12-08-tas-grenade-prediction, N3: with the grenade latch no object stands in for another (a thrown grenade
	// is used up at its MS_HIDDEN as live), so a grenade dropped without a throw is predicted whatever was thrown before.
	// Refused: a thrown grenade not used up yet (live destroys it at its MS_HIDDEN; dropped, it would keep its m_thrown
	// without an owner), and one whose used-up reject is still on its way (its drop would send a second reject).
	if (!destroys && TasFrozenGrenadesActive())
	{
		CMissile* missile			= smart_cast<CMissile*>(item);
		CGrenade* grenade			= smart_cast<CGrenade*>(item);
		destroys					= (missile && !missile->destroy_time()) || (grenade && (!grenade->Useful() || grenade->TasThrown()));
		for (u32 i = 0; grenade && !destroys && i < (u32)s_drop_pending.size(); ++i)
			destroys				= s_drop_pending[i].destroys && s_drop_pending[i].id == grenade->ID();
		return destroys ? TasFrozenRefuse("drop", item) : false;
	}
	if (!destroys)
	{
		CMissile* missile			= smart_cast<CMissile*>(item);
		CGrenade* grenade			= smart_cast<CGrenade*>(item);
		destroys					= (missile && !missile->destroy_time())
									|| (grenade && (!grenade->Useful() || TasEdWorldGrenadesThrown(grenade) > 0));
	}
	return destroys ? TasFrozenRefuse("drop", item) : false;
}

void TasFrozenDropOp()
{
	if (TasFrozenDropsActive())
		++s_epoch;
}

static void fw_drop_request(CInventoryItem* item, bool destroys)
{
	if (!item || !TasFrozenDropsActive())
		return;
	TasFrozenDropOp					();
	SFwPendingDrop					drop;
	drop.id							= item->object().ID();
	drop.tick						= TasEdSessionRunTick();
	drop.logged						= false;
	drop.destroys					= destroys;
	s_drop_pending.push_back		(drop);
	if (destroys)
		Msg							("[tas_editor] drop requested: %s id=%u tick=%d epoch=%u (used up: live destroys it)", *item->object().cNameSect(), (u32)drop.id, drop.tick, s_epoch);
	else
		Msg							("[tas_editor] drop requested: %s id=%u tick=%d epoch=%u", *item->object().cNameSect(), (u32)drop.id, drop.tick, s_epoch);
}

void TasFrozenDropRequest(CInventoryItem* item)
{
	fw_drop_request					(item, false);
}

void TasFrozenDropRequestUsedUp(CInventoryItem* item)
{
	// Design 2026-12-05-tas-reload-prediction, R5: not TasFrozenDropRefuse, which refuses a !Useful() item by design; the
	// reject's H_SetParent(0) runs with TasFrozenDropRejecting(id) set, so CWeaponAmmo::OnH_B_Independent destroys nothing.
	fw_drop_request					(item, true);
}

bool TasFrozenDropPendingTake(u16 id)
{
	bool found						= false;
	bool destroys					= false;
	for (u32 i = 0; i < (u32)s_drop_pending.size(); )
	{
		if (s_drop_pending[i].id == id)
		{
			destroys				= destroys || s_drop_pending[i].destroys;
			s_drop_pending.erase	(s_drop_pending.begin() + i);
			found					= true;
		}
		else
			++i;
	}
	if (!found)
		return false;
	// The second operation of the drop (D5): a world mid-drop has an epoch no checkpoint holds.
	++s_epoch;
	if (destroys)
		Msg							("[tas_editor] drop reject: %s id=%u epoch=%u (used up: kept, not destroyed)", fw_drop_name(id), (u32)id, s_epoch);
	else
		Msg							("[tas_editor] drop reject: %s id=%u epoch=%u", fw_drop_name(id), (u32)id, s_epoch);
	return true;
}

void TasFrozenDropRejectingBegin(u16 id)
{
	s_drop_rejecting				= id;
}

void TasFrozenDropRejectingEnd()
{
	s_drop_rejecting				= 0xffff;
}

bool TasFrozenDropRejecting(u16 id)
{
	return g_tas_world_frozen && s_drop_rejecting != 0xffff && s_drop_rejecting == id;
}

bool TasFrozenDropInFlight(LPSTR why, u32 why_size)
{
	// The release rule (D5): a pending drop completes at the actor's reject, at most one tick after its request (a window
	// drop: the request in the frame of T, Fdrop and the reject in the frame of T+1; the key: Fdrop and the reject in one
	// tick). It can no longer complete when its object is gone or destroying, when it is no longer the actor's (it left by another way; the
	// reject of a moved item takes it as well), or when it is still the actor's without Fdrop 8 ticks after the request
	// (the request was refused before Fdrop, or the item sits in no list CInventory::Update reads). Such an id leaves the
	// set with a log line; the 8-tick rule never releases an item with Fdrop set (its reject comes with the actor's next update).
	const int tick					= TasEdSessionRunTick();
	for (u32 i = 0; i < (u32)s_drop_pending.size(); )
	{
		const SFwPendingDrop& d		= s_drop_pending[i];
		CObject* object				= g_pGameLevel ? Level().Objects.net_Find(d.id) : 0;
		CInventoryItem* item		= object ? smart_cast<CInventoryItem*>(object) : 0;
		LPCSTR reason				= 0;
		if (!object || object->getDestroy() || !item)
			reason					= "the item is gone";
		else if (!g_actor || object->H_Parent() != g_actor)
			reason					= "the item is no longer the actor's";
		else if (!item->GetDrop() && d.tick >= 0 && tick >= 0 && tick - d.tick >= 8)
			reason					= "no reject 8 ticks after the request";
		if (!reason)
		{
			++i;
			continue;
		}
		Msg							("[tas_editor] drop released: %s id=%u tick=%d (%s)", object ? *object->cNameSect() : "-", (u32)d.id, d.tick, reason);
		s_drop_pending.erase		(s_drop_pending.begin() + i);
	}
	if (s_drop_pending.empty())
		return false;
	// One line per request that keeps a capture from being taken (the window's own refusals come first, so this shows only
	// when a drop's window closed in the drop's tick).
	SFwPendingDrop& first			= s_drop_pending.front();
	if (!first.logged)
	{
		first.logged				= true;
		Msg							("[tas_editor] drop in flight at tick %d: %s id=%u (no checkpoint until its reject)", tick,
									 fw_drop_name(first.id), (u32)first.id);
	}
	if (why && why_size)
		sprintf_s					(why, why_size, "a predicted drop is in flight (%s id=%u)", fw_drop_name(s_drop_pending.front().id),
									 (u32)s_drop_pending.front().id);
	return true;
}

void TasFrozenDropPark(CObject* item)
{
	if (!item)
		return;
	const u16 id					= item->ID();
	if (std::find(s_drop_parked.begin(), s_drop_parked.end(), id) == s_drop_parked.end())
		s_drop_parked.push_back		(id);
	g_tas_frozen_parked_n			= (u32)s_drop_parked.size();
	const Fvector& p				= item->Position();
	Msg								("[tas_editor] drop parked: %s id=%u at %.3f,%.3f,%.3f", *item->cNameSect(), (u32)id, p.x, p.y, p.z);
}

void TasFrozenDropUnpark(u16 id)
{
	if (!g_tas_frozen_parked_n)
		return;
	xr_vector<u16>::iterator it		= std::find(s_drop_parked.begin(), s_drop_parked.end(), id);
	if (it == s_drop_parked.end())
		return;
	s_drop_parked.erase				(it);
	g_tas_frozen_parked_n			= (u32)s_drop_parked.size();
	// D5: taking a parked drop back in a frozen tick (a use pickup) is an ownership operation the checkpoints do not hold
	// (the item's parent, inventory and shell): one epoch operation, so a restore never crosses it.
	if (g_tas_world_frozen && TasFrozenDropsActive())
		++s_epoch;
	Msg								("[tas_editor] drop unparked: id=%u (taken) epoch=%u", (u32)id, s_epoch);
}

void TasFrozenDropsLevelUnload()
{
	fw_drops_clear					(true);
}

bool TasFrozenIsParkedDrop(const CObject* object)
{
	if (!g_tas_frozen_parked_n || !object || object->H_Parent())
		return false;
	return std::find(s_drop_parked.begin(), s_drop_parked.end(), object->ID()) != s_drop_parked.end();
}

// ------------------------------------------------------------------------------------------------ part D (plan step S7)
// D1 and D4: the game's reads of the real keyboard and mouse buttons. Hand play (no session, or the switch 0, or no program,
// or the block off) reads the devices as vanilla does.
bool TasRealInputHidden()
{
	if (g_tas_editor_session)
		return true;
	return g_tas_replayer_ui_isolation && g_tas_block_real_input && TASReplayerIsRunning() && TASLockstepActive();
}

BOOL TasGameKeyState(int dik)
{
	if (TasRealInputHidden())
		return FALSE;
	return pInput->iGetAsyncKeyState(dik);
}

BOOL TasGameBtnState(int btn)
{
	if (TasRealInputHidden())
		return FALSE;
	return pInput->iGetAsyncBtnState(btn);
}

bool TasUiIsolationActive()
{
	return g_tas_replayer_ui_isolation && !g_tas_world_frozen && TASReplayerIsRunning() && TASLockstepActive();
}

bool TasUiTickClock()
{
	return (g_tas_world_frozen && TasFrozenWindowsActive()) || TasUiIsolationActive();
}

// D2: the fresh-process UI state of the level's dialogs and the game cursor (UI 512,384 = raw 0,0; the visibility stays the
// game's). In an editor session the live cursor is the one reset (D1), never the editor's pointer.
// The reset is armed at the program's start (and when it crosses a load) and done before the program's first window or
// cursor input: at once when a level dialog is open, else when a level dialog opens (CDialogHolder::StartMenu, before the
// dialog shows) or the program writes the cursor (set_cursor_axis). Nothing else reads the game cursor or the hidden
// dialogs' state in between (CUICursor moves only in an open dialog's OnMouse), so the program's windows see the same state
// as with a reset at its start; a program that never opens a window nor writes the cursor (a setup program of hand play)
// leaves the hand-play cursor and windows as they were.
static bool s_ui_armed				= false;

static void ui_isolation_reset_now()
{
	s_ui_armed						= false;
	lv_set_pos						(0.f, 0.f);
	FwWinVec none;
	fw_all							(none, 2);
}

void TasUiIsolationReset()
{
	s_ui_armed						= false;
	if (!TasUiIsolationActive())
		return;
	if (fw_sp() && HUD().GetUI()->MainInputReceiver())
		ui_isolation_reset_now		();
	else
		s_ui_armed					= true;
}

void TasUiIsolationDue()
{
	if (!s_ui_armed)
		return;
	if (!TasUiIsolationActive())
	{
		// The program stopped (or the world froze) before it used a window: nothing to do; the next start arms again.
		if (!TASReplayerIsRunning())
			s_ui_armed				= false;
		return;
	}
	ui_isolation_reset_now			();
}

void TasUiIsolationDialog(CDialogHolder* holder)
{
	if (s_ui_armed && fw_level_holder(holder))
		TasUiIsolationDue			();
}

bool TasUiIsolationArmed()
{
	return s_ui_armed && g_tas_replayer_ui_isolation && TASReplayerIsRunning() && TASLockstepActive();
}

void CLevel::tas_ui_isolation_reset()
{
	TasUiIsolationReset				();
}

void CLevel::tas_ui_isolation_due()
{
	TasUiIsolationDue				();
}

// The item cell under a point of a dialog: the deepest shown window there (as the event log's window_at), then up to the
// cell that holds it.
static CUICellItem* fw_cell_at(CUIWindow* root, float x, float y)
{
	CUIWindow* hit					= root;
	for (int guard = 0; guard < 64; ++guard)
	{
		CUIWindow* next				= 0;
		CUIWindow::WINDOW_LIST& l	= hit->GetChildWndList();
		for (CUIWindow::WINDOW_LIST::reverse_iterator it = l.rbegin(); it != l.rend(); ++it)
		{
			CUIWindow* c			= *it;
			if (!c->IsShown())
				continue;
			Frect r;				c->GetAbsoluteRect(r);
			if (x >= r.x1 && x < r.x2 && y >= r.y1 && y < r.y2)
			{
				next				= c;
				break;
			}
		}
		if (!next)
			break;
		hit							= next;
	}
	for (CUIWindow* w = hit; w && w != root; w = w->GetParent())
		if (CUICellItem* cell = smart_cast<CUICellItem*>(w))
			return cell;
	return 0;
}

// Switch 0 (plan D): the live and true runs keep the leftover cursor and decide the double click by real time, the frozen
// world does neither. A press of a frozen tick in the level's dialog before any cursorX/cursorY of the program raises the
// leftover notice; a left press on the cell of the item the dialog's last left press was on, 1 to 125 ticks later, the
// double-click notice (TasEdWorldUiDoubleClick decides warning or unvouching). The presses are followed with either switch
// value, so that a switch changed in a session still pairs them.
void TasFrozenWindowPress(CUIDialogWnd* dlg, int dik, float x, float y)
{
	if (!TasFrozenWindowsActive() || !dlg || !fw_level_holder(dlg->GetHolder()))
		return;
	if (dik != MOUSE_1 && dik != MOUSE_2)
		return;
	const bool notices				= !g_tas_replayer_ui_isolation;
	if (notices && !g_tas_cursor_written)
		TasEdWorldUiLeftover		();
	if (dik != MOUSE_1)
		return;
	const int tick					= TasEdSessionRunTick();
	CUICellItem* cell				= fw_cell_at(dlg, x, y);
	PIItem item						= cell ? (PIItem)cell->m_pData : 0;
	const u16 id					= item ? item->object().ID() : u16(0xffff);
	if (notices && id != 0xffff && dlg == s_db_dlg && id == s_db_id && s_db_tick >= 0 && tick > s_db_tick)
		TasEdWorldUiDoubleClick		(unsigned(tick - s_db_tick));
	s_db_dlg						= dlg;
	s_db_id							= id;
	s_db_tick						= tick;
}
