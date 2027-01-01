#pragma once

// What the panels show for a node (outline rows, timeline pips, inspector heading, world badges;
// spec 11.1, X8) and for an item (action chips). Definitions are in TasEdNodeView.inl.
//
// BuildNodeViews gives rows in script order, of two kinds, following the document's definition of
// a jump (SJump, FindJumps) and nothing else:
// - a plain row for node n when n is 0 ("Start") or when n's wait does not belong to a jump (it is
//   not a jump's airborne node, ground node or wait after landing): its wait and its own items;
// - a jump row for every jump: its take-off run, airborne node, ground node and wait after landing.
//   It follows the plain row of its take-off node when that node has one (a gate with a jump is
//   "Gate", then "Jump", on the same tick), otherwise it stands where its take-off node stands.
// Rows are not one per node; identify a row by `node`, never by its position in the list. A jump
// row's node is the jump's airborne node, so every row's node is unique and the document's node
// edits (eEditDeleteNode, eEditInsertNode, eEditInsertJump, eEditMoveNode) act on the whole jump.

#include <string>
#include <vector>
#include "TasEdModel.h"
#include "../ui/TasUiTheme.h"

namespace tased {

enum ENodeCategory { eCatStart = 0, eCatTrigger, eCatKeys, eCatLook, eCatPulse, eCatMacro, eCatConsole };
// tick: plain row, the tick of the node's wait (TokenTick), 0 for the start; jump row, the tick of the
// take-off (the take-off node's wait, 0 for node 0); -1 when never reached (then reached is FALSE).
// For a jump row, strafed and jump_side are the state the jump runs with (side 0 auto, 1 left, 2
// right): those of SJump where a token of the script decides them, else the model's ambient state
// (IEditorModel::AmbientStrafebot, off and auto when it is unknown). strafe_ambient: no token decides
// whether the bot runs (the console's value does); the detail then says "ambient: on" or "ambient:
// off" (spec R8). A plain row has strafed FALSE, jump_side -1, strafe_ambient FALSE.
struct SNodeView {
	int node; ENodeCategory category; ui::Color color; std::string title, detail; int tick; bool reached; bool is_jump; bool strafed; int jump_side; bool strafe_ambient;
	int jump;          // jump row: index into FindJumps' result; plain row: -1
	int takeoff_node;  // jump row: the node that holds +jump (what eEditSetJumpStrafed and eEditDeleteJump take); plain row: -1
	int tick_landing;  // jump row: the tick at which ground() resolved; -1 when not reached and for a plain row
	int tick_end;      // jump row: the tick at which the wait after landing resolved (the landing tick without one), -1 when not reached; plain row: tick
};
void BuildNodeViews(const IEditorModel& model, std::vector<SNodeView>& out);
// The strafebot state a jump runs with, from the state in force after its take-off node's items
// (DeriveStates): a part that no token decides is the model's ambient one (off and auto while that is
// unknown). out_ambient: whether the bot runs is the ambient state's choice, not the script's.
void JumpRunState(const IEditorModel& model, const SNodeState& state, bool& out_on, int& out_side, bool& out_ambient);
// "ambient: on" or "ambient: off" by the model's ambient state, "ambient" while it is unknown.
std::string AmbientStrafeText(const IEditorModel& model);      // title "Gate", "Jump", "Strafe jump", "Timer 100 steps", "Start"; detail "yaw -35 · W D", "right · 11.8 m"
// The items a row shows as chips, in order: RowItems of the document (core/TasEdDocument.h), which
// is also what a copy of the row carries (CopyRow). Plain row: the node's items before a take-off
// run, then the run's presses that hold from there on (RunHoldIsFromHere). Jump row: the run without
// +jump, without strafebot tokens and without those presses, then (from *out_first_landing on) the
// ground node's items without strafebot tokens and without a next jump's run.
void ViewItems(const IEditorModel& model, const SNodeView& view, std::vector<int>& out_items, int* out_first_landing = 0);
// RunHoldIsFromHere (core/TasEdDocument.h) decides which presses of a run are the take-off node's.
// "hold W", "yaw -35.0", "strafebot right", "use". A jump's own chip text comes from its row
// (SNodeView), not from its +jump item.
std::string ItemChipText(const SItem& item);
ui::Color   ItemColor(const SItem& item);

}
