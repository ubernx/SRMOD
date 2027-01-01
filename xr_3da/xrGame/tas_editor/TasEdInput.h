#pragma once

// The editor's input (spec 11.8, 15, amendments U2, U5): a receiver of its own on top of the game's
// input stack while a session is open, the editor's key table file, text entry and the synthetic
// events of the test driver. Real keyboard and mouse input reaches the editor and nothing else: not
// the game's binds, not the replayed script's input stream. The key table is the editor's own
// (core/TasEdKeys.h) and never touches the game's binds.
//
// This header names the front end's types without including their headers (core/TasEdModel.h and
// TasEdSession.h define the same enum names), so that the session's files can include it.

namespace tased {

struct SShellInput;
struct SKeyTable;

void InputAttach();                    // captures the editor's receiver (console re-shown on top if it was visible); called at session start and after every level load
void InputDetach();
// Real events since the last call, merged with synthetic events of the test driver. acted: the shell
// gets the frame (false: it is built and dropped, and the dump's last_action stays).
void InputBuildFrame(SShellInput& out, bool acted = true);
void InputPostSynthetic(LPCSTR event_text);                            // "move x y", "down b", "up b", "wheel d", "key <name>", "keyup <name>", "text <chars>"; x and y in device pixels
const SKeyTable& InputKeys(); bool InputSaveKeys(); void InputResetKeys();   // $app_data_root$\tas_editor_keys.ltx

// Additions of this task.
bool InputBindKey(LPCSTR action_id, int slot, LPCSTR key_name, string256& out_error);   // tas_editor_bind: changes the table and saves the file
void InputCancelDrag(bool reload);     // a load starts (reload) or the application loses focus: held buttons are let go and the drag in progress is cancelled (InputTakeCancel)
int InputTakeCancel();                 // the cancel of a drag not yet given to the shell (SShellInput::cancel_drag: 0, 1 focus or console, 2 reload), once
bool InputKeysTaken();                 // the receiver is on top of the input stack
void InputMouse(int& x, int& y);       // the cursor in device pixels
LPCSTR InputLastAction();              // the action id of the key pressed last, "-" when that key has none (or none was pressed)
// The shell (TasEdFrame.cpp) takes the frame built once per frame of an open session and carries out
// the actions of its keys; InputBuildFrame records the action of the key pressed last.

// Additions of fix round 1 of Task 12.
bool InputCursorVisible();             // the shared UI cursor is shown (the dump's cursor=<0|1>)
LPCSTR InputTypedText();               // the text of the frames built since the receiver was attached, at most 64 characters (the dump's text=)
void InputForceNumLock(int state);     // tas_editor_ui numlock <on|off|real>: 1 or 0 force the NumLock state and synthetic keys are translated into text like real ones; -1: the system's state, synthetic keys type nothing
bool InputDevToggleInventory();        // tas_editor_ui dialog inventory (a switch of the test driver): the game's inventory key pressed in the game's UI, as the key does; false when the UI refused it
void InputDevDeactivate();             // tas_editor_ui deactivate (a switch of the test driver): the receiver loses its focus, as at Alt+Tab (IR_OnDeactivate)

}
