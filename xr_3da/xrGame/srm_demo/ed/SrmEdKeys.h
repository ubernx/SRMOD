#pragma once

// The key table of the demo editor (spec H.5, H.10.2 step 3): the actions with their default keys, and which command
// each one is. Data, not code: the shell looks a key up with srmui::ActionForKey and runs the command of the action.
// Held actions (fly, roll, look) are states, not commands: their command is CMD_NONE and the input layer reads them with
// EdHeldFromKeys. The file demos\srm_demos_keys.ltx has the format of the TAS editor's key file (srmui::ParseKeys).
// Pure.

#include "SrmEdTypes.h"
#include "../../srm_ui/SrmUiKeys.h"

namespace srmd { namespace ed {

enum EEdAction {
	eActFlyForward = 0, eActFlyBack, eActFlyLeft, eActFlyRight, eActFlyDown, eActFlyUp, eActFlyFast, eActRollLeft, eActRollRight, eActLook,
	eActRollLevel, eActViewFree, eActViewFollow, eActViewFirst, eActViewThird, eActViewPath, eActPathView,
	eActPlay, eActStepForward, eActStepBack, eActStep10Forward, eActStep10Back, eActSlower, eActFaster, eActToStart, eActToEnd, eActStopReturn,
	eActKeyPrev, eActKeyNext, eActEventPrev, eActEventNext, eActKeySet, eActSpeedKey, eActLookTarget, eActBookmarkAdd, eActBookmarkNext,
	eActRangeIn, eActRangeOut, eActNudgeBack, eActNudgeForward, eActShotPlay, eActLoop, eActFrame, eActGrid, eActHud,
	eActOutline, eActInspector, eActPanels, eActCamGo1, eActCamGo2, eActCamGo3, eActCamGo4, eActCamStore1, eActCamStore2, eActCamStore3, eActCamStore4,
	eActRender, eActCheck, eActDelete, eActUndo, eActRedo, eActSave, eActCopy, eActPaste, eActDuplicate, eActSelectAll,
	eActTrail, eActEffects, eActPlugin, eActCount };         // eActPlugin stays the last: the help page leaves it out without a plug-in

// The command of an action, with its argument i. CMD_NONE for the held ones.
struct SEdKeyCommand { EEdCmd id; int i; };

const srmui::SActionTable& EdActions();                   // the table of H.5, in the order of EEdAction
const SEdKeyCommand& EdActionCommand(int action);          // CMD_NONE for an action out of range
const char* const kEdKeysFile = "srm_demos_keys";          // in eFolderKeys

// The held states of the frame from the names of the keys that are down (as the engine's bind command spells them,
// mouse2 included). With Ctrl down only look holds: Ctrl suppresses the unmodified actions. alt, ctrl and shift are
// the modifier keys themselves; shift is also the default key of "fly fast".
void EdHeldFromKeys(const srmui::SKeyTable& keys, const char* const* down, int count, bool alt, bool ctrl, bool shift, SEdHeld& out);

// A key name for people: "kSPACE" is "Space", "kLBRACKET" is "[", "mouse2" is "Right mouse". Empty for an empty slot.
void EdKeyTitle(const char* engine_name, char* out, size_t cap);
// Both keys of an action for the help page and the buttons: "Ctrl+Z", "F5", "Z / Numpad 4". Empty: not bound.
void EdActionKeys(const srmui::SKeyTable& keys, int action, char* out, size_t cap);

}}
