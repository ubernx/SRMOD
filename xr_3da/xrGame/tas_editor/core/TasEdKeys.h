#pragma once

// The editor's own key table (spec 15 and 21.7 X12): actions with two key slots each, key names as
// the engine's bind command spells them (the table in xr_3da/xrGame/xr_level_controller.cpp).
// Definitions are in TasEdKeys.inl.
//
// Actions with Ctrl and actions without are two sets: within a set a key belongs to one action and
// binding it again moves it; the same key may do one action alone and another with Ctrl. Esc
// (kESCAPE) and the console key (SKeyTable::console_key, kGRAVE unless the game says otherwise)
// are fixed and cannot be bound. The mouse buttons have fixed roles (spec X12): mouse1 and mouse3
// cannot be bound, mouse2 only to Look. The file is one line
// "action primary [secondary]" per action, "none" for an empty primary slot; ';' and '#' start
// comments.

#include <string>

namespace tased {

enum EEditorAction { eActFlyForward = 0, eActFlyBack, eActFlyLeft, eActFlyRight, eActFlyUp, eActFlyDown, eActFlyFast, eActLook, eActFocus,
	eActCameraFree, eActCameraFollow, eActCameraFirstPerson, eActCameraTop, eActToggleSnap, eActNextSnap, eActToggleOutline, eActToggleInspector, eActToggleStats,
	eActTogglePalette, eActHidePanels, eActPlayPause, eActStepForward, eActStepBack, eActStep10Forward, eActStep10Back, eActNextNode, eActPrevNode, eActToStart, eActToEnd,
	eActLiveRun, eActDelete, eActUndo, eActRedo, eActSave, eActCopy, eActPaste, eActDuplicate,
	eActInsertGate, eActInsertTimer, eActAddJump, eActAddStrafeJump, eActToggleStrafebot, eActToggleForward, eActToggleBack, eActToggleLeft, eActToggleRight,
	eActYawFineMinus, eActYawFinePlus, eActYawCoarseMinus, eActYawCoarsePlus, eActTimerMinus, eActTimerPlus, eActStopReturn, eActPlayFromSelection, eActLoopSelection,
	eActVerify, eActSelectAll,
	// Camera bookmarks (spec 11.7, plan 3 Task 24): recall a bookmark (F1 to F4), and save the camera as one (Ctrl+F1 to Ctrl+F4).
	eActBookmarkLoad1, eActBookmarkLoad2, eActBookmarkLoad3, eActBookmarkLoad4, eActBookmarkSave1, eActBookmarkSave2, eActBookmarkSave3, eActBookmarkSave4,
	eActCount };    // defaults for the second block: spec X12
struct SActionInfo { const char* id; const char* title; bool ctrl; bool hold; const char* default_primary; const char* default_secondary; };   // key names as the game's bind command uses them (kW, kSPACE, mouse2, ...)
const SActionInfo& ActionInfo(EEditorAction a);                    // an action out of range has an empty description
struct SKeyTable { std::string key[eActCount][2]; std::string console_key = "kGRAVE"; };   // console_key: the engine name of the key bound to the console; not part of the key file

void DefaultKeys(SKeyTable& out);                                   // the table of spec 15
// Starts from the defaults. FALSE when the text holds no binding at all; out then holds the defaults.
bool ParseKeys(const std::string& file_text, SKeyTable& out);       // lines "action primary [secondary]"; unknown actions and names are skipped
std::string WriteKeys(const SKeyTable& table);
// key_name in any case; 0 or "" empties the slot; an unknown name, slot or action changes nothing.
// Refused: kESCAPE, table.console_key, mouse1, mouse3, and mouse2 for every action but Look.
void BindKey(SKeyTable& table, EEditorAction a, int slot, const char* key_name);   // a key belongs to one action of the group: binding moves it; Esc and the console key are refused
// A Ctrl key bound to an action does it whatever ctrl_down says.
int  ActionForKey(const SKeyTable& table, const char* key_name, bool ctrl_down);   // -1 when none; actions with ctrl need it, the others must not have it

}
