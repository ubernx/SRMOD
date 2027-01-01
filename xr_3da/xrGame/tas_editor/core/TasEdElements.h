#pragma once

// The elements of the TAS editor's palette (spec 11.3 with X5, X6 and X15) and the document edits
// that placing one produces. Definitions are in TasEdElements.inl.
//
// - Every hold, pulse, function and wait of the replayer's language is produced by some element.
// - Elements whose token the user must write (Include, Console, the functions with a number) are
//   placed with a placeholder; the inspector opens their chip as a text field (ItemIsFreeText).
// - ends_prediction marks the items of spec 7.6 that end a frozen-world run: the loading-stage wait (and
//   the elements that may write one: Include, Console command). No pulse does since W17 (design
//   2026-11-25-tas-pulses-keep-prediction): the session decides per pulse. The holds of fire and zoom do
//   not since W18 (design 2026-11-27-tas-fire-zoom-prediction): the frozen world runs them.
// - node is a row's node value (SNodeView::node). When it is a jump's airborne node, a trigger or a
//   jump element is inserted after the jump (the node is passed on unchanged, the document does
//   that); a hold, look, pulse or console element goes to the jump's take-off node.
// - The edits of one placement are applied in order, inside one edit group, each on the result of
//   the one before. Node numbers that an earlier edit of the list creates are worked out on a
//   scratch copy of the document.
// - ambient_strafebot is IEditorModel::AmbientStrafebot(): every strafebot-related edit carries it
//   in SEdit::d.
// - Gates: a new gate takes the shape of the gate at or before the node (2 by 3 by 0.2 when there
//   is none). Placed on a node it stands where that gate stands (the start zone when there is no
//   gate before it); placed in the world it stands at the position, across the path: path_yaw_deg
//   is the direction of the path as the script measures yaw (0 along +z, positive towards +x), and
//   the zone's yaw is its negative (the zone's thin axis then lies along the path).
// - Measure: Split writes "split_<n>=zone(...)" (n the first free number from 1) with a gate's shape
//   and yaw: it stands across the route like a gate, thin along it (TasEdStats.h: a split is entered
//   as a gate is). Reference point appends a point to "reference_path=x,y,z | x,y,z | ...", Ruler
//   produces no edit (it is view state only).
// - A hold element on a plain row toggles the row's key (RowKeyState, RowHoldEdits) as the
//   inspector's key pad does: from that node on. On a jump row it toggles against the state after
//   the run.
// - Jump chain: the jumps follow each other with nothing between them; each takes off on the
//   landing tick of the one before, the last waits 4 steps after landing. They are inserted after
//   the same node in reverse order, so that no node of the script comes between them.

#include <string>
#include <vector>
#include "TasEdDocument.h"
#include "TasEdViewState.h"
#include "TasEdNodeView.h"
#include "../ui/TasUiDraw.h"

namespace tased {

enum EElementTab { eTabTriggers = 0, eTabKeys, eTabLook, eTabPulses, eTabMacros, eTabConsole, eTabMeasure, eTabCount };

// Element ids, in palette order (the id is the index into the table).
enum EElementId {
	eElGate = 0, eElTimerSteps, eElTimerMs, eElAirborne, eElGround,
	// the lift tokens (design 2026-11-21-tas-elevator, 9; primer fast and turn: design 2026-12-04-tas-elevator-optimizations, 11)
	eElSpeedH, eElSpeedV, eElLiftPrimer, eElLiftBounce, eElLiftAccel, eElLiftPrimerFast, eElLiftTurn, eElLiftExit,
	eElLoadingStage, eElLevelChange,
	eElForward, eElBack, eElMoveLeft, eElMoveRight, eElWalk, eElCrouch, eElLeanLeft, eElLeanRight, eElJumpHold, eElFire, eElZoom, eElAutosprint,
	eElYaw, eElPitch, eElYawSpeed, eElPitchSpeed, eElTurnLeft, eElTurnRight, eElLookUp, eElLookDown, eElCursorX, eElCursorY,
	eElPulseJump, eElSprint, eElUse, eElDrop, eElInventory, eElMedkit, eElBandage, eElKnife, eElPistol, eElRifle, eElNade, eElBinoc, eElBolt,
	eElReload, eElAmmoType, eElLauncher, eElFiremode, eElQuicksave, eElQuickload, eElPause, eElEscape, eElTimeAccel, eElTimeDecel, eElMouse1, eElMouse2,
	eElJump, eElStrafeJump, eElJumpChain, eElInclude,
	eElConsole, eElStrafebotOn, eElStrafebotOff, eElTrace, eElTrail, eElQuickHardLoad,
	eElSplit, eElReference, eElRuler,
	eElementIdCount
};

struct SElement { int id; EElementTab tab; const char* label; ui::EIcon icon; bool ends_prediction; };   // ends_prediction: spec 7.6 items, marked in the palette
int  ElementCount(); const SElement& Element(int index);
const char* ElementTabLabel(EElementTab tab);
ui::Color   ElementTabColor(EElementTab tab);
bool ElementIsTrigger(int element_id);                         // the Triggers tab: a wait

const int kJumpChainLength = 3;                                // jumps of a Jump chain: each takes off on the landing tick of the one before, the last waits 4 steps

// The edits that dropping an element produces. node < 0 with a world position means "new gate node there".
void ElementEditsOnNode(int element_id, const SDocument& doc, int node, const SViewState& view, int ambient_strafebot, std::vector<SEdit>& out);
void ElementEditsInWorld(int element_id, const SDocument& doc, int after_node, const float position[3], float path_yaw_deg, const SViewState& view, int ambient_strafebot,
                         std::vector<SEdit>& out);
// A trigger element dropped on the trigger's row of the inspector: replaces the wait of node (not 0,
// not a node of a jump). FALSE when the element is no trigger or the node has no wait of its own.
bool ElementReplaceWait(int element_id, const SDocument& doc, int node, SEdit& out);

// The hold names of the option strip's keys (SViewState::jump_keys), with a leading '!' when they
// are for this jump only: the text of eEditInsertJump.
std::string JumpKeysText(const SViewState& view);

// The state in force after node k's own items (the items before own_end, which is the first item of
// a take-off run at its end, else the node's end_item); states is DeriveStates' result.
SNodeState StateAtOwnEnd(const SDocument& doc, const std::vector<SNode>& nodes, const std::vector<SNodeState>& states, int k, int own_end);
// The end of node k's own items: the first item of the take-off run of a jump that takes off there,
// else the node's end_item.
// The keys of node k's plain row (the inspector's key pad, a hold element on the row): the state
// after its own items, plus the presses of a take-off run at its end that the jump does not release
// on landing (RunHoldIsFromHere: they hold from that node on, so they are the row's keys).
SNodeState RowKeyState(const SDocument& doc, int k);
// The edits of a click on a key of node k's plain row (on: from here on; off: no longer from here):
// - on, when the jump that takes off at k presses the key for that jump only (pressed in its run,
//   released at its landing): the landing release goes, so the run's press holds from here on;
// - off, when the run's press holds from here on: that press goes (the jump runs without the key),
//   and a release is added when the key is still held from before;
// - else eEditSetHold on k.
void RowHoldEdits(const SDocument& doc, int k, int hold_opcode, std::vector<SEdit>& out);

// What a placement adds, worked out on a scratch copy: the row to select (SNodeView::node: the
// node that the last eEditInsertNode of the list created, or the airborne node of the jump that the
// last eEditInsertJump created; -1 when the list adds no row) and, when the last edit adds an item
// whose text the user writes (ItemIsFreeText), that item's index in the result (else -1).
// FALSE when the document refuses an edit of the list.
bool PlacementResult(const SDocument& doc, const std::vector<SEdit>& edits, int& out_row, int& out_free_item);
// Items whose text or number is edited in place (spec 11.3): console commands, run(...), dropped
// tokens, and the functions (yaw, pitch, cursorX, cursorY, yawspeed, pitchspeed).
bool ItemIsFreeText(const SItem& item);

// For placing elements in the world (the world layer): the extents of the gate at or before node k
// (the default shape when there is none); a gate's zone of that shape at center, turned to yaw and
// pitch (degrees); the node that a node edit's material lands in when inserted after node a (a
// jump's last node for its airborne or ground node, else a; see "after node a" in TasEdDocument.h).
void ElementGateShapeBefore(const SDocument& doc, int k, float out[3]);
tasg::SZone ElementGateZone(const float center[3], const float shape[3], float yaw_deg, float pitch_deg);
int ElementInsertedAfter(const SDocument& doc, int a);

// A number as the editor writes it (Task 16 of plan 2, the play test's P26): v rounded to decimals
// places (the step of its field, 10^-decimals), as the nearest float of that decimal, so that the
// script's shortest number text (tasg::FormatFloatShortest) is the decimal the editor shows: 177.5,
// not 177.50002. The rounding is the decimal one of printing with that many places and reading it
// back; a multiplication by 0.1 (what a fast floating-point model makes of a division by 10) is not
// exact. -0 is 0. Values a user sets are written with kEditDecimals (3) decimals; a gate yaw the editor derives from the path with kDerivedAngleDecimals (1).
float SnapToStep(float v, int decimals);

// The token an element writes, for its tooltip ("+forward", "waitPH(10)", "jump"); empty when it
// writes a structure (a jump, a gate's zone) or nothing.
std::string ElementTokenText(int element_id);

// Convert (spec 11.4, plan 3 Task 24): the wait of node (a node of BuildNodes) changes its kind and keeps
// its tick, so that nothing else in the script changes its tick (spec X17). A gate (zone) becomes a timer
// that resolves on the gate's tick: waitPH with the ticks from the tick the node before resolved on (the
// tick the wait begins on). A timer (waitPH or waitMS) becomes a gate across the path where the actor is
// on the timer's tick, with the shape of the gate before it (the default without one), thin along the
// path, placed so that the actor first meets it on that tick (its near face on the movement of that
// tick). One edit, eEditSetItem of the wait item, which is one undo step. FALSE with the reason in words
// when the node has no gate or timer, is a wait of a jump, did not resolve, follows a node that did not
// resolve, or (to a gate) the actor does not move on that tick or no such gate resolves on it.
bool ConvertWaitEdit(const IEditorModel& model, int node, SEdit& out, std::string& out_why);

// The marker zones of the older replayer (spec 6.6, 12; plan 3 Task 24). ParseMarkerZones reads the text of
// a level's zone file ($app_data_root$\tas_markers\<level key>.zones.txt) as the replayer reads it: one zone
// per line, "cx, cy, cz | l, h, w, yaw, pitch" (a "key =" before it is allowed), ';' and '#' start a comment
// line, a line that is no zone is skipped.
void ParseMarkerZones(const std::string& text, std::vector<tasg::SZone>& out);
// The import of marker zones as gates: every zone the predicted path enters becomes a gate node with that
// zone, at the tick on which the path first enters it, by the rule of every placing (spec X17): it goes
// after the last node that resolved before that tick, and a timer that follows it gives up the ticks the
// gate costs, so that nothing else in the script changes its tick. A tick inside a jump puts the gate
// into the jump as X17 does: into its air (after the -jump of its airborne node) before the landing, into
// its wait after landing (after its ground(); that waitPH gives up the gate's ticks) from the landing on.
// The edits are made on the present document in the order they are given and are applied in one edit
// group (one undo step): the gate of the latest tick first. A zone is skipped, with its reason in
// skipped, when the path does not enter it, when it is a gate of the script already, when another wait
// resolves on its tick, when the jump has no room for a gate where the path enters it (a jump without a
// wait after landing, or the gate would not resolve before the landing or before that wait's end), and
// when the path there is not simulated yet.
struct SMarkerImport { std::vector<SEdit> edits; std::vector<std::string> skipped; int zones; int imported; };
void MarkerZoneImportEdits(const IEditorModel& model, const std::vector<tasg::SZone>& zones, SMarkerImport& out);
// The whole import, for the menu's entry and the console command: the zone file's text from the model
// (IEditorModel::MarkerZonesText), the edits, and their application in one edit group. FALSE with the
// reason in out_summary when nothing was imported; otherwise out_summary says how many were and why
// the others were not.
bool ImportMarkerZones(IEditorModel& model, SMarkerImport& out, std::string& out_summary);

}
