#pragma once

// The game's own loot and inventory windows in the TAS editor's frozen ticks (plan 2026-12-03-tas-loot-live-vs-true, A1,
// A4, A6). With tas_editor_predict_loot 1 a frozen tick's `use` on a lootable corpse and `inventory` open the real
// CUICarBodyWnd / CUIInventoryWnd through the game's own paths (CActor::ActorUse -> CUIGameSP::StartCarBody, CUIGameSP's
// inventory key), and the script's cursor cells and clicks drive them: no click has a meaning written here.
// What this module adds around the windows, all inside an editor session and only while its world is frozen:
//  - the frozen world's own game cursor, swapped into CUICursor for the frames that run frozen ticks (the editor keeps its
//    own pointer meanwhile); a frozen run's cursorX/cursorY write it (TASReplayer.cpp set_cursor_axis, g_tas_frozen_cursor);
//  - a fresh frozen UI at every takeover (cursor at UI 512,384 hidden, no hover, no press time, buttons normal, no
//    capturer), the frozen cursor and the windows' state per checkpoint, the live windows' state put back at unfreeze;
//  - the dialogs' Update once per frozen tick, never on a hold frame; the double click decided by the tick clock;
//  - the windows closed silently (no info to the actor) before a restore or a program stop;
//  - gates: the infos of the windows and the corpse's known infos are not sent (Lua is not run in a frozen tick), eat,
//    attach, detach, artefact activation and unload magazine are refused with a notice, and so is a drop with
//    tas_editor_predict_drops 0 (with 1 only a drop that destroys its item, below), the left shift ActorUse reads is
//    "up", UI sounds are muted;
//  - A5 (plan step S6): the not-predicted notice (bit 25, named) for a refused operation, for a corpse's info portion the
//    actor does not hold yet, and for the loot of a dead stalker whose death drop is not in the save;
//  - A4: the tas_radar_exo_loot set is applied to the frozen corpse at the takeover, before the first checkpoint.
//  - A2 (plan step S4): the window's own transfer runs. move_item (the loot window's reject and take) opens the server's
//    frozen foreign-event filter for its two events, so the corpse drops the item (the drop's activation side steps run as
//    live) and the actor takes it; the inventory window's to-slot, to-belt and to-ruck reach the actor as live;
//  - A3a: the frozen world's epoch, the number of ownership and inventory-place operations it ran since its boot (each
//    reject, take, to-slot, to-belt, to-ruck: a transfer counts 2). The checkpoints store it and every restore follows
//    the epoch rule (core/TasEdCheckpointPolicy.h EpochRestoreDecision): a checkpoint holds no ownership state.
//  - Drops (design 2026-12-05-tas-drop-prediction, D1-D6), with tas_editor_predict_drops 1 as well (TasFrozenDropsActive):
//    the actor's drop (the inventory window's SendEvent_Item_Drop, the drop key's CActor::g_PerformDrop) runs the game's
//    own chain, so the predicted inventory, slots, active item and weight are the live ones. The request puts the item's
//    id into the pending set (one epoch operation); the actor's reject (Actor_Events.cpp) takes it out (one more) and,
//    right after H_SetParent(0), parks the item: a parked drop collides with nothing while the world is frozen
//    (Physics.cpp NearCallback), is never joined (tas_editor/TasEdPhysics.cpp can_join) and stays where its activation
//    left it. Where it lands is not predicted. No checkpoint is captured while a drop is pending or the actor's drop
//    torso motion plays (TasEdSavestateWorld.cpp StateWorldCanCapture). A drop whose item the game destroys (a used-up
//    item: !Useful(), a missile without destroy time), the bolt's (infinite, outside ALife) and a grenade's of a section
//    the frozen world has thrown stay refused (bit 25): the frozen world destroys nothing.
//  - Reloads (design 2026-12-05-tas-reload-prediction), with tas_editor_predict_reload 1 as well (TasFrozenReloadActive):
//    the weapon's own reload runs; the ammo box it empties is a predicted drop (TasFrozenDropRequestUsedUp) whose reject
//    keeps the object (TasFrozenDropRejecting: no DestroyObject), so items, weight and the inventory hash equal live.
//  - Medkits and bandages (design 2026-12-07-tas-eat-prediction), with tas_editor_predict_eat 1 as well
//    (TasFrozenEatActive): the actor's eat runs (CInventory::Eat); the item it empties is a predicted drop as a reload's
//    box is (CEatableItem::OnH_A_Independent keeps it while TasFrozenDropRejecting); each eat is one epoch operation.
//  - Grenades (design 2026-12-08-tas-grenade-prediction), with tas_editor_predict_grenades 1 as well
//    (TasFrozenGrenadesActive): the ammo type key switches the grenade in hand, a thrown grenade is used up as live, and its
//    flight, fuse and blast are predicted.
// With tas_editor_predict_loot 0 nothing here acts: the frozen world keeps today's loot window mirror (UIGameSP.cpp) and
// its epoch stays 0.
//
// Input and time isolation (plan 2026-12-03-tas-loot-live-vs-true, part D):
//  - D1, always, editor sessions only: the editor has its own pointer. While the editor's input is attached the live
//    world's game cursor is kept apart (the live cursor) and swapped into CUICursor for every frame of a live world, as the
//    frozen cursor is for frozen ticks; between the frames (the render, the editor's own frame) CUICursor holds the
//    editor's pointer, which the real mouse moves. The real keys and buttons read "up" for game code inside a session
//    (TasRealInputHidden: the left shift is the editor's own fly key).
//  - D2-D4, behind tas_replayer_ui_isolation (TASReplayer.h; default 0), for the editor's live run and the true run alike,
//    only while TASReplayerIsRunning() under lockstep outside a frozen world: the game cursor at UI 512,384 and the
//    level dialogs' state fresh for the program's windows: armed at its start and when it crosses a load, done before its
//    first window or cursor input (TasUiIsolationReset, TasUiIsolationDue, TasUiIsolationDialog); the double click
//    on the tick clock (TasUiTickClock); the real keys and buttons "up" for game code while the real-input block is on.
//  - Switch 0, prediction only: a window click before any cursorX/cursorY of the program uses the leftover cursor (point
//    notice, bit 26), and every double click (two presses on one cell 1..125 ticks apart) is decided by real time (bit 27,
//    a warning, for presses 1..10 ticks apart; bit 28, unvouching, for 11..125). TasFrozenWindowPress.

#include "../TASEditorHost.h"	// g_tas_world_frozen, g_tas_editor_session, g_tas_editor_hold

class CDialogHolder;
class CUIDialogWnd;
class CUIWindow;
class CInventoryItem;
class CObject;

extern int	g_tas_editor_predict_loot;		// console: tas_editor_predict_loot 0|1 (default 1)
extern bool	g_tas_frozen_events_pass;		// xrServer_process_event.cpp: the frozen foreign-event filter lets events pass (set only around the frozen exo apply and a frozen move_item)

// g_tas_world_frozen && g_tas_editor_session && tas_editor_predict_loot.
bool	TasFrozenWindowsActive		();
// 0 no dialog is the level's main input receiver, 1 the loot window, 2 the inventory window, 3 another dialog.
int		TasFrozenWindowKind			();
// A frozen world with the switch on has the real loot or inventory window open (the checkpoint refusals).
bool	TasFrozenWindowOpen			();

// The session (tas_editor/*.cpp).
void	TasFrozenCursorSwapIn		();						// PlanFrame: a frame that runs frozen ticks
void	TasFrozenCursorSwapOut		();						// PlanFrame start, RenderCamera
bool	TasFrozenCursorEditorMoveBy	(float dx, float dy);	// TasEdInput.cpp: FALSE = not swapped, the caller moves CUICursor
bool	TasFrozenCursorEditorSetPos	(float ux, float uy);
bool	TasFrozenCursorEditorGetPos	(float& ux, float& uy);
bool	TasFrozenCursorEditorVisible(bool& vis);			// the editor's pointer's visibility while a game cursor is swapped in
// D1: the live world's game cursor. Begin takes it from CUICursor when the editor's input is attached (TasEdInput.cpp
// InputAttach); End puts its position back into CUICursor at the detach. LiveSwapIn: PlanFrame of a live world (every plan,
// the hold frames too: their dialog Update reads the game cursor); the swap out is TasFrozenCursorSwapOut.
void	TasLiveCursorSessionBegin	();
void	TasLiveCursorSessionEnd		();
void	TasLiveCursorSwapIn			();
void	TasFrozenWindowsWorld		(bool frozen);			// TasEdWorldSetFrozen, after the flag
void	TasFrozenWindowsAdvance		();						// TasEdAdvance.cpp AdvFreeze: the frozen cursor goes on from the live one
void	TasFrozenWindowsCkCapture	(u32 tick);
void	TasFrozenWindowsCkRestore	(u32 tick);
void	TasFrozenWindowsSilentClose	(LPCSTR why);			// before a restore or a program stop
void	TasFrozenWindowsWhy			(LPCSTR why);			// OnFrozenPulse: the pulse a dispatched window may close by
void	TasFrozenWindowsSessionEnd	();

// The game's sites (each behind g_tas_world_frozen at the caller where it is cheap).
bool	TasFrozenHolderFrame		(CDialogHolder* holder);	// CDialogHolder::OnFrame: FALSE skips the dialogs' Update (hold frame)
void	TasFrozenDialogEvent		(CDialogHolder* holder, CUIDialogWnd* dlg, bool open);	// StartMenu / StopMenu: the editor's loot lines
bool	TasFrozenInfoSkip			();						// InventoryUtilities::SendInfoToActor
bool	TasFrozenCarBodyInfoSkip	(u16 other_id);			// CUICarBodyWnd::InitCarBody: the corpse's known infos (A5: a notice when one is new to the actor)
bool	TasFrozenRefuse				(LPCSTR what, CInventoryItem* item);	// eat, drop, attach, detach, artefact, unload: TRUE = refused, bit 25 "<what>|<section>"
void	TasFrozenCellMade			(CUIWindow* cell);		// create_cell_item: a cell made in a frozen tick has no press time
bool	TasFrozenLShift				();						// CActor::ActorUse: the left shift (up while TasRealInputHidden)
bool	TasFrozenUiMuted			();						// UI sounds of the windows

// A2 and A3a (plan step S4).
bool	TasFrozenTransferBegin		();						// move_item: TRUE = a frozen transfer (2 operations), the filter open until End
void	TasFrozenTransferEnd		(bool began);
void	TasFrozenPlaceOp			();						// CUIInventoryWnd::ToSlot / ToBelt / ToBag sent its event in a frozen tick
u32		TasFrozenEpoch				();						// the frozen world's operations since its boot (0 with the switch off)
// The session: 0 at every boot (and the session's reset), the checkpoint's at a restore. Every call empties the pending
// drops (no checkpoint holds one); 0 also empties the parked drops (a world at epoch 0 has run no drop: a boot).
void	TasFrozenEpochSet			(u32 epoch);

// Drops (design 2026-12-05-tas-drop-prediction). With tas_editor_predict_drops 0 (or TasFrozenWindowsActive() false)
// every function here is a no-op returning false, except TasFrozenDropRefuse, which is then TasFrozenRefuse("drop").
extern int	g_tas_editor_predict_drops;		// console: tas_editor_predict_drops 0|1 (default 1)
extern u32	g_tas_frozen_parked_n;			// the number of parked drops (Physics.cpp NearCallback's early out)
// D1: TasFrozenWindowsActive() && tas_editor_predict_drops.
bool	TasFrozenDropsActive		();
// D6: TRUE = the drop of item is refused (bit 25 "drop|<section>"), only while TasFrozenWindowsActive(): with the
// switch 0 always; with 1 when the game would destroy the item at the drop (!Useful(): an empty ammo box, a used-up
// eatable; the bolt; a missile without destroy time; a spent grenade), and for a grenade of a section the frozen world
// has thrown (its objects stand in for grenades live has used up: TasEdWorldGrenadesThrown).
bool	TasFrozenDropRefuse			(CInventoryItem* item);
// D5: the epoch operation of a drop (one at the request, one at the reject's take).
void	TasFrozenDropOp				();
// D5: a frozen tick asked the game to drop item (SendEvent_Item_Drop sent its event, g_PerformDrop set Fdrop): one epoch
// operation, the id into the pending set (log line). No-op unless TasFrozenDropsActive().
void	TasFrozenDropRequest		(CInventoryItem* item);
// Design 2026-12-05-tas-reload-prediction, R5: as TasFrozenDropRequest for a used-up item the game destroys live (a
// reload's emptied ammo box, CWeaponMagazined::ReloadMagazine after Drop()): no TasFrozenDropRefuse, the pending entry is
// marked as destroying (log lines). No-op unless TasFrozenDropsActive().
void	TasFrozenDropRequestUsedUp	(CInventoryItem* item);
// D3/D5: CActor::OnEvent's reject of id: TRUE when id was pending (a predicted drop); it leaves the set (one epoch
// operation). FALSE for every other reject (move_item, a drop of a live tick).
bool	TasFrozenDropPendingTake	(u16 id);
// D5: TRUE while a predicted drop is between its request and the actor's reject (StateWorldCanCapture refuses then; why
// gets the reason). A pending id that can no longer complete is released first, with a log line.
bool	TasFrozenDropInFlight		(LPSTR why, u32 why_size);
// D3: the actor's reject of a predicted drop, right after H_SetParent(0): the item is a parked drop until anyone takes it
// (TasFrozenDropUnpark from CPhysicsShellHolder::deactivate_physics_shell), a boot or the session's end. Taking a parked
// drop back in a frozen tick is one epoch operation (D5): a restore never crosses it.
void	TasFrozenDropPark			(CObject* item);
void	TasFrozenDropUnpark			(u16 id);
// R5 (design 2026-12-05-tas-reload-prediction): the actor's reject of a predicted drop sets its id around H_SetParent(0)
// (Begin/End); TasFrozenDropRejecting(id) is TRUE only then, in a frozen tick, for that id: CWeaponAmmo::OnH_B_Independent
// then skips DestroyObject (the frozen world destroys no object) and still sets m_ready_to_destroy.
void	TasFrozenDropRejectingBegin	(u16 id);
void	TasFrozenDropRejectingEnd	();
bool	TasFrozenDropRejecting		(u16 id);
// The level's objects are removed (CLevel::remove_objects: a reboot, a load, the level's end): the pending and parked
// drops are forgotten first, so the teardown's rejects of the actor's items are no predicted drops.
void	TasFrozenDropsLevelUnload	();
// D3: object is a parked drop (it has no parent and its id is parked). FALSE at once while none is parked.
bool	TasFrozenIsParkedDrop		(const CObject* object);

// Reloads (design 2026-12-05-tas-reload-prediction, R1). With tas_editor_predict_reload 0 (or TasFrozenDropsActive()
// false) a frozen tick refuses every reload as before (CWeaponMagazined::TryReload, bit 19).
extern int	g_tas_editor_predict_reload;	// console: tas_editor_predict_reload 0|1 (default 1)
// TasFrozenDropsActive() && tas_editor_predict_reload: the frozen world runs the weapon's own reload (R3), except a
// launcher's grenade mode, RPG7, RG6, a tri-state reload and an unload into a new box (R6, bit 25 "reload|<section>").
bool	TasFrozenReloadActive		();

// Medkits and bandages (design 2026-12-07-tas-eat-prediction, M1-M3). With tas_editor_predict_eat 0 (or
// TasFrozenDropsActive() false) the frozen world runs no eat: the pulses keep their notices (FrozenPulseRule,
// CSession::OnFrozenPulse) and an eat that still reaches CInventory::Eat in a frozen tick is refused (bit 25 "eat").
extern int	g_tas_editor_predict_eat;		// console: tas_editor_predict_eat 0|1 (default 1)
// TasFrozenDropsActive() && tas_editor_predict_eat: the actor's medkit and bandage keys run the game's own eat
// (CInventory::Eat -> CEatableItem::UseBy -> the condition deltas, a portion used); an emptied item goes through the
// drop chain as a used-up predicted drop (TasFrozenDropRequestUsedUp), so the frozen world destroys nothing.
bool	TasFrozenEatActive			();
// CInventory::Eat of the actor's inventory in a frozen tick, before UseBy: TRUE = refused (the switch is 0: bit 25
// "eat|<section>", nothing eaten). FALSE: the eat runs; the actor's health and stamina before it are kept for End.
bool	TasFrozenEatBegin			(CInventoryItem* item);
// After UseBy (and the emptied item's Drop()): one epoch operation (the portion count no checkpoint holds, so a
// restore never crosses an eat), the log line, the electra band moved by the eat's deltas (M4) and, when used_up,
// TasFrozenDropRequestUsedUp(item).
void	TasFrozenEatEnd				(CInventoryItem* item, bool used_up);

// Grenades (design 2026-12-08-tas-grenade-prediction, N1). tas_editor_predict_grenades is latched when the world is frozen
// (TasFrozenWindowsWorld(true), before its TasFrozenWindowsActive() early return) and cleared at the unfreeze, so a change
// takes effect at the next freeze (a boot, a reload, an advance). With 0 (or TasFrozenDropsActive() false: a thrown grenade
// leaves the inventory through the drop chain) the frozen world keeps the stand-in model of design
// 2026-11-27-tas-fire-zoom-prediction 3.3: every refusal, notice, horizon rule and hash is the one before.
extern int	g_tas_editor_predict_grenades;	// console: tas_editor_predict_grenades 0|1 (default 1)
// TasFrozenDropsActive() && the latch: the ammo type key with a grenade in hand runs the game's own type switch (N2), a
// thrown grenade is used up as live (N3), its ghost explodes on its fuse and its blast lands on the actor (N4-N11).
bool	TasFrozenGrenadesActive		();

// Part D (plan step S7).
// Game code reads the real keyboard and mouse buttons as up: inside an editor session (D1), or with
// tas_replayer_ui_isolation 1 while a program runs under lockstep with the real-input block on (D4). Never inside
// CInput: the replayer's stop key, Alt+F4, the editor's own keys and the vanilla release loop read the real state.
bool	TasRealInputHidden			();
BOOL	TasGameKeyState				(int dik);				// the game's read of a real key: FALSE while TasRealInputHidden
BOOL	TasGameBtnState				(int btn);				// the game's read of a real mouse button: FALSE while TasRealInputHidden
// tas_replayer_ui_isolation 1 and a program runs under lockstep outside a frozen world (D2, D3).
bool	TasUiIsolationActive		();
// CUIWindow::OnMouse: the double click is decided by the tick clock (a frozen world with the real windows, or
// TasUiIsolationActive), else by real time as in vanilla.
bool	TasUiTickClock				();
// CLevel::tas_ui_isolation_reset (D2): arms the reset (done at once when a level dialog is open).
void	TasUiIsolationReset			();
// CLevel::tas_ui_isolation_due (set_cursor_axis): the armed reset is done now.
void	TasUiIsolationDue			();
// CDialogHolder::StartMenu, before the dialog shows: a level dialog opens, the armed reset is done now.
void	TasUiIsolationDialog		(CDialogHolder* holder);
// The reset is armed and not yet done (the advance's freeze starts the frozen cursor fresh then).
bool	TasUiIsolationArmed			();
// CUIDialogWnd::IR_OnKeyboardPress, a mouse button press in a frozen tick before the window takes it: the switch-0 notices.
void	TasFrozenWindowPress		(CUIDialogWnd* dlg, int dik, float x, float y);
