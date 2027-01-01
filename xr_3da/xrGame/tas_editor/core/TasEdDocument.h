#pragma once

// The script document of the TAS editor (spec 9, amendments R7, R8, R10, X5, X6): every physical
// line of a script file with its own line ending, the items of [script_event] in the replayer's
// token order, the [script_stats] header and the [editor] values; the nodes, states and Jump
// compounds derived from the items; edit commands that rewrite only the spans they touch; and an
// undo history. Definitions are in TasEdDocument.inl.
//
// Classification and values always come from tasg (xr_3da/TASScriptGrammar.h). A script that is
// opened and written back without edits is byte-identical.

#include <string>
#include <utility>
#include <vector>
#include "TASScriptGrammar.h"

namespace tased {

const int kEditDecimals = 3;   // the decimals of every value a user sets in the editor: angles, look speeds, zones
const int kDerivedAngleDecimals = 1;   // a gate yaw the editor derives itself from the path (placing a gate, converting a timer, moving a gate along the path): the path's float noise sits in the third decimal

enum EItemKind { eItemHold = 0, eItemPulse, eItemFunction, eItemWait, eItemInclude, eItemConsole, eItemRaw };
struct SLine { std::string raw; std::string eol; int section;            // one physical line without its ending; section: 0 other, 1 script_stats, 2 script_event, 3 editor
               // A line that eEditInsertNode split off the line above (split TRUE) and the blanks it took from the end
               // of that line (split_blanks): eEditDeleteNode of the node joins the two lines again with them.
               bool split = false; std::string split_blanks; };
struct SItem { EItemKind kind; tasg::STokenInfo info; int line; int begin, end; };   // token = lines[line].raw.substr(begin, end - begin); items are in the replayer's token order
struct SHeader { std::string script_type, level_name, start_zone_text, save_name; bool has_start_zone; tasg::SZone start_zone; bool autostart; };
struct SDocument {
	std::vector<SLine> lines; std::vector<SItem> items; SHeader header;
	std::vector<std::pair<std::string, std::string> > editor;    // [editor] keys in file order
	std::string default_eol;                                      // the file's most frequent line ending, "\r\n" for a new document
	bool read_only; std::string read_only_reason;
};
// node 0 has wait_item -1; [first_item, end_item) are the items that run when the wait resolves.
// [first_line, end_line): node 0 from its first item's line (the first [script_event] header when it
// has none), every other node from the line of its wait; up to the line of its last token, inclusive.
// label: the label="..." of a ";@" line directly above the line whose first wait is this node's wait.
struct SNode { int wait_item; int first_item, end_item; int first_line, end_line; std::string label; };
struct SNodeState { unsigned holds; bool autosprint; float yawspeed, pitchspeed; bool yawspeed_set, pitchspeed_set; int strafebot; int strafebot_side; };   // holds: bit (opcode - 1); strafebot -1 ambient, 0, 1; side -1 ambient
// A jump (spec 9.2 and X6), identified by its take-off node T (node): the last item of T is +jump,
// node T+1 has the wait airborne() and exactly one item, -jump, and node T+2 has the wait ground().
// Nothing else is required.
// - The take-off run of a node that ends in +jump is that +jump with the unbroken run of items directly
//   before it in the node that are hold-on tokens, function tokens (yaw, pitch, yawspeed, pitchspeed,
//   cursorX, cursorY) or strafebot tokens; [first_takeoff_item, item_plus_jump] is the jump's run. The
//   pin never belongs to a run: the pin is, in node 0, the leading tas_strafebot token and the leading
//   tas_strafebot_side token, at most one of each and only while they are the first items of node 0.
// - The ground node belongs to the jump as a whole, except a take-off run of the next jump at its end
//   (a jump on the landing tick). Its leading run of hold releases [first_landing_release,
//   end_landing_release) are the landing releases (an empty range when there are none).
// - The waitPH of node T+3 is the wait after landing (item_wait_after, else -1) only when node T+3
//   holds no items, or nothing but the take-off run of a jump that takes off there. node_last is that
//   waitPH node when there is one, else the ground node.
// strafed and side are the strafebot state in force on the take-off node.
struct SJump {
	int node; int item_plus_jump, item_airborne, item_minus_jump, item_ground, item_wait_after; bool strafed; int side;
	int node_last; int first_landing_release, end_landing_release; int first_takeoff_item;
};

bool ParseScript(const std::string& file_bytes, const std::string& file_base_name, SDocument& out);   // FALSE only when the bytes are not an accepted script (then out.read_only_reason says why)
std::string WriteScript(const SDocument& doc);
// The text of an export of the document (WriteScript of a copy): with keep_verification FALSE the values of the
// verified_ keys of [editor] are emptied (they speak of the saved text, not of this one), and when the header has
// no save_name and save_name is not empty, it is set (as a save does). A read-only document is written as it is
// (it cannot be edited: its keys stay and no save_name is added). The document itself is not changed.
std::string ExportScriptText(const SDocument& doc, bool keep_verification, const std::string& save_name);
SDocument NewScript(const char* script_type, const char* level_name, const tasg::SZone* start_zone, const char* save_name, int strafebot_ambient);   // CR LF, canonical layout of spec 9.4; strafebot_ambient < 0 writes no pin
void BuildNodes(const SDocument& doc, std::vector<SNode>& out);
void DeriveStates(const SDocument& doc, const std::vector<SNode>& nodes, std::vector<SNodeState>& out);  // state in force after each node's items
void FindJumps(const SDocument& doc, const std::vector<SNode>& nodes, std::vector<SJump>& out);
// TRUE when item, in jump's take-off run, presses a key that the jump does not release among its
// landing releases: the key is held from the take-off node on. Such a press is the take-off node's
// own key (its plain row lists and shows it, core/TasEdNodeView.h), not the jump row's. A jump that
// takes off on another jump's ground node (no plain row) keeps listing it.
bool RunHoldIsFromHere(const SDocument& doc, const SJump& jump, int item);
// The items a row of the outline shows as its own, in order: the chips of ViewItems
// (core/TasEdNodeView.h) and what CopyRow copies. jump < 0: the plain row of node (node 0, or a node
// whose wait belongs to no jump): its items before a take-off run, then the run's presses that hold
// from there on (RunHoldIsFromHere). jump >= 0: the row of jumps[jump]: its run without +jump, without
// strafebot tokens and, when its take-off node has a plain row, without those presses; then (from
// *out_first_landing on) its ground node's items without strafebot tokens and without a next jump's run.
// Two conditions of a row, one definition for every caller (RowItems, the node views, the elements):
// the end of node k's own items (before the run of a jump that takes off at k), and whether node k's
// wait belongs to a jump (its airborne node, ground node or wait after landing).
int OwnItemsEnd(const std::vector<SNode>& nodes, const std::vector<SJump>& jumps, int k);
bool WaitInJump(const std::vector<SJump>& jumps, int k);
void RowItems(const SDocument& doc, const std::vector<SNode>& nodes, const std::vector<SJump>& jumps, int node, int jump, std::vector<int>& out_items, int* out_first_landing = 0);
std::string EventSource(const SDocument& doc);                                                           // what the replayer's line stage joins
// TRUE when item is a strafebot console token: which 0 for tas_strafebot, 1 for tas_strafebot_side;
// value 0, 1 (or 0, 1, 2 for the side), -1 when the console changes nothing. The token is read as
// the game's console reads it: the name exactly as written ("Tas_Strafebot" is no command), the
// argument as CCC_Boolean and CCC_Integer take it ("true" and any other word are 0).
bool StrafebotToken(const SItem& item, int& which, int& value);

// The canonical text of a token (spec 9.5): keywords as the replayer's messages spell them (waitPH,
// waitMS, loadingStage, cursorX, yaw, ...), holds and pulses lower case, zones through
// tasg::FormatZoneText, numbers through tasg::FormatFloatShortest; console and dropped tokens trimmed.
std::string CanonicalToken(const std::string& token_text);

// "After node a" (eEditInsertNode, eEditInsertJump, eEditMoveNode): the airborne or ground node of a
// jump means that jump's last node; node a is split before its take-off run, the new material
// follows the rest of node a, and the run moves to the end of the last new node. A node without a run
// gets the new material after its last item. A moved run keeps its own bytes; new tokens are canonical.
// eEditInsertNode takes no node's own items: when node a has a plain row, the presses of the run that
// hold from node a on (RunHoldIsFromHere) stay at the end of node a's items, and only the rest of the
// run moves behind the new wait.
//
// Strafebot state (spec R8): a state is (on, side). The ambient state of an unpinned script travels in
// SEdit::d: -1 unknown, otherwise on + 2 * side. Each part is pinned or not on its own (the pin: see
// SJump); a part that an edit must restore after a jump while no token decides it there (the
// ambient state) is restored with its value from d, never pinned at the head of the script (Task 16
// of plan 2), and an unknown d refuses the edit. A strafed jump is wrapped: its own strafebot tokens are the first items of its run (behind
// a user's token there, see standings), and after the landing releases of its ground node the state
// from before them is restored, both parts; then every strafebot token of the editor (see standings)
// that does not change the state at its place is removed, and a restore that the next jump's tokens
// directly undo. The clean-up runs only when the edit wrote, removed or moved a strafebot token. No
// restore is written after the last jump of the script: the replayer puts the user's values back
// when a program stops; so after eEditSetJumpStrafed on the last jump the ordinary nodes after its
// landing run with that jump's state. A plain jump inside a strafed stretch is the mirror image (off
// before, on after). The clean-up also removes a token that a
// later token of the same part overrides with only strafebot tokens between them in one node: no
// replayer step can observe it.
//
// Standings: when an edit begins, every strafebot token stands as the pin (see SJump), in a jump's
// take-off run, in a jump's ground node, or as the user's (everything else: the own items of an
// ordinary node). The edit treats each token by that standing, whatever it does to the text around
// it. A user's token is never removed, moved or rewritten, except by an edit that names it or its
// node (eEditSetItem, eEditDeleteItem, eEditMoveItem, eEditReplaceText, eEditSetStrafebot on its
// node, deleting or moving its node); this holds also when the edit puts a jump directly behind it,
// so that the token then stands in that jump's take-off run: the jump's own tokens are added after
// it, and the state before the jump is the one in force behind it. From the next edit on it stands
// in the run. One exception by the plan's rule: eEditSetStrafebot rewrites the state from that node
// on, so it also removes a user's later toggles in other nodes, up to the next change, that no longer
// change anything (see eEditSetStrafebot below). The pin is never removed or rewritten except by eEditPinStrafebot (and by
// eEditSetStrafebot on node 0, which sets the state from the start). Tokens of a run or a ground
// node are the editor's: wrapping, restoring and the clean-up add, remove and rewrite them. The
// states are always derived from all tokens, whatever their standing. A jump's own token that an
// edit would make the first item of node 0 (by deleting or moving what stood before it) goes, and
// the jumps get their states again; a wrap that would stand there is preceded by a pin from d.
//
// SEdit::d is read by eEditInsertJump, eEditSetJumpStrafed, eEditSetStrafebot, eEditDeleteJump,
// eEditDeleteNode, eEditMoveNode and eEditSetHold: the ambient state, -1 unknown (MakeEdit's default),
// otherwise on + 2 * side (eEditDeleteNode and eEditMoveNode of an ordinary node and eEditSetHold
// need it only when a jump's token goes from the front of node 0, see above). A structural jump edit
// (eEditDeleteJump, eEditDeleteNode of a jump's node, eEditMoveNode of a jump, a plain
// eEditInsertJump) pins a part only when its token would stand first in node 0; an ambient state it
// must restore after the jump is written there from d. A jump that
// ran with the ambient state (no token before it decided its state) keeps it while no token decides
// its state at its new place; a jump moved to a place where a token decides it is wrapped with the
// ambient value of d, so that it still runs with the ambient state, and with d = -1 the move is
// refused. A script without strafebot tokens stays without them, except a plain eEditInsertJump with
// an odd d (ambient on): it writes off before the jump, and before another jump also on after the
// jump; when the new jump is the last one, only the off before it is written (no restore after it).
// eEditSetJumpStrafed on and then off again does not give such a script its text back either (rulings
// R15 and P2:112): the restore stays (ambient off: tas_strafebot 0 before the jump; ambient on:
// tas_strafebot 0 before and tas_strafebot 1 after it; a jump at the head of node 0: a pin). Only undo
// gives the text back.
// When the ambient value is needed (a restore, a pin) and d is -1, the edit is refused.
//
// ApplyEdit counts the jumps before and after every edit and refuses an edit that changes the count
// otherwise than its kind demands: +1 for eEditInsertJump, -1 for eEditDeleteJump, for
// eEditDeleteNode of an airborne or ground node and for eEditInsertNode into a jump's air (b = 1), +1 for
// eEditDeleteNode and eEditMoveNode of the only wait in a broken jump's air,
// any change for eEditSetItem, eEditDeleteItem,
// eEditMoveItem and eEditReplaceText, none for every other kind. It also refuses an edit (other than
// eEditReplaceText) after which a line is a section header or a comment that was none before: a
// token that starts with '[' and ends with ']', or starts with "//", standing first on its line.
enum EEditKind {
	eEditInsertNode,      // a = node to insert after (see "after node a"), text = the wait token; c = 1: a following timer of the same kind (waitPH, waitMS) is shortened by the inserted count (X5);
	                      // c = 2: a following waitPH of any new wait is shortened by value, in the waitPH's own unit: the physics steps of the ticks the new wait costs (every wait
	                      // costs a tick at the least; a tick is Info's lockstep steps, Task 20 of plan 2);
	                      // c = 3: a following waitMS likewise, by value milliseconds (value ticks times the ms of one tick).
	                      // c = 1, 2, 3: a count larger than the following wait's is refused; the shortened wait keeps the spelling of its argument (its blanks and decimals).
	                      // b = 1: into a jump's air (a = that jump's airborne node): the wait goes directly after its -jump, before its ground() (spec X5: an element
	                      // placed on a tick inside a jump stands there). The jump is then no compound any more (its items are single rows); its tokens stay
	                      // where they are. Taking the only wait out of such a jump's air again (eEditDeleteNode, eEditMoveNode) forms the jump again (+1 jump).
	                      // b = 2: into a jump's wait after landing (a = that jump's ground node, the jump has such a wait): the wait goes directly after ground(),
	                      // before the wait after landing, which c = 2 shortens, so that the sum of the ticks stays and what follows keeps its tick. The jump stays a
	                      // compound.
	eEditDeleteNode,      // a = node (not 0). The airborne or ground node of a jump: the jump is deleted as by eEditDeleteJump (d = ambient). Any other node (a
	                      // take-off node and a jump's wait after landing too): its wait, its annotation and its items except a take-off run, which joins the
	                      // node before; a line that eEditInsertNode split for the node (SLine::split; the wait stands first on its line, then "; " and the
	                      // run) is joined again, with the blanks the split took
	eEditMoveNode,        // a = node (not 0, not a jump's wait after landing), b = node to put it after (in the numbering before the move, see "after node a").
	                      // The airborne or ground node of a jump moves the whole jump (its run, airborne node, ground node without a next jump's run, wait
	                      // after landing; d = ambient); any other node moves its wait and its items except a take-off run, which joins the node before.
	                      // A label moves with its node's wait and stays directly above it; where the layout cannot keep it, the move is refused
	                      // ("the label cannot be kept")
	eEditAddItem,         // a = node, b = position among the node's items (-1 at the end), text = the token (not a wait); at the end see eEditSetHold
	eEditSetItem,         // a = item, text = the new token
	eEditDeleteItem,      // a = item
	eEditMoveItem,        // a = item (not a wait), b = destination node (numbering after the item is removed), c = position (-1 at the end, see eEditSetHold)
	eEditSetHold,         // a = node, b = hold opcode, c = 1 on or 0 off; a later toggle that becomes redundant is removed. New tokens go before a take-off
	                      // run; a jump's airborne node takes none; on a ground node a release joins the landing releases, anything else follows them;
	                      // the jump hold of a take-off node is refused. d = ambient, when a jump's token goes from the front of node 0
	eEditSetStrafebot,    // a = node, b = 0 or 1, c = side or -1; d = ambient, read when a part it sets is not pinned: -1 (the default) is unknown and
	                      // refuses, otherwise on + 2 * side; value is read only when d is 0, as the ambient on-state with side 0 (d = 0 with value 1
	                      // is d = 1). A click on the state the node runs with (the ambient value where no token decides a part) changes nothing; a
	                      // click on another state writes its tokens at the node, never a pin at the head of the script, and only for the part that
	                      // differs from the state before the node. The state changes from that node on: the node's own tokens of the parts it sets are replaced, and the later
	                      // toggles that no longer change anything are removed, up to the first one that does, in ordinary nodes too (the user's
	                      // tokens as well). A change of one jump only is eEditSetJumpStrafed. On a jump's ground node the token follows the
	                      // landing releases; a jump's airborne node takes none
	eEditSetZone,         // a = item of a zone wait (-1: the start_zone of the header), zone
	eEditSetValue,        // a = item, value = the number of a wait or function; only the text between the parentheses changes (a wait keeps the spelling of its argument). Refused: a value that is not
	                      // finite, a negative count of a wait, a count of waitPH or loadingStage that is not a whole number
	eEditSetHeader,       // a = key (0 script_type, 1 level_name, 2 start_zone, 3 save_name, 4 autostart), text = the value
	eEditSetEditorValue,  // text = "key=value"; the [editor] section is added at the end of the file when it is missing
	eEditSetLabel,        // a = node (not 0), text = the label, empty clears it
	eEditInsertJump,      // a = node to insert after (see "after node a"), b = 1 strafed, c = side (0 auto, 1 left, 2 right), value = ticks after landing
	                      // (< 0: no waitPH), text = the take-off run, then optionally '|' and the landing, d = ambient. The run: words separated
	                      // by spaces, in their order before +jump, a leading '!' when the hold names are for this jump only (released after the
	                      // landing, in their order); a word is a hold name (pressed), '+' and a hold name (pressed and held from there on, never
	                      // released) or a function token without spaces (yaw(20), pitch(5), ...). The landing: tokens separated by ';' that follow
	                      // the landing releases on the ground node (no wait, no strafebot token). Tokens are written canonical. Every other jump
	                      // keeps its strafebot state. A part that is -1 (b = -1, or c = -1 with b = 1) runs with the ambient state, as a jump that
	                      // no token decides: it is written only where a token decides it at the new place, then from d (a copy of such a jump,
	                      // see SRowCopy)
	eEditPinStrafebot,    // b = on (0, 1), c = side (0, 1, 2): tas_strafebot b; tas_strafebot_side c as the first tokens of node 0
	eEditReplaceText,     // a = first line, b = number of lines, text = their new text (lines separated by "\n" or "\r\n", written with the document's line ending)
	eEditSetJumpStrafed,  // a = a jump's take-off node, b = 0 plain or 1 strafed, c = side (0 auto, 1 left, 2 right), d = ambient; exactly that jump
	                      // changes. No restore is written after the last jump of the script (the replayer puts the user's values back when a program stops)
	eEditDeleteJump       // a = a jump's take-off node: +jump, the airborne node, the ground wait, the jump-only keys (a landing release with its hold-on in
	                      // the run), the jump's own strafebot tokens (those of its run and of its ground node) and the wait after landing go, with the
	                      // labels of the nodes that go; every other token stays, in order, at the end of the take-off node. Every other jump keeps its
	                      // strafebot state; d = ambient
};
struct SEdit { EEditKind kind; int a, b, c; float value; int d; std::string text; tasg::SZone zone; };
SEdit MakeEdit(EEditKind kind, int a = 0, int b = 0, int c = 0, float value = 0.f, const std::string& text = std::string(), int d = -1);   // d -1: ambient unknown
bool ApplyEdit(SDocument& doc, const SEdit& edit, std::string* out_error = 0);   // FALSE leaves the document unchanged

// A copy of a row (Duplicate, copy and paste): what the row shows as its own (RowItems) is what the
// copy carries, apart from the document it came from. What the document derives by its standing rules
// is not part of it and is derived again where it lands: the pin, the releases paired to a jump's keys
// for this jump only, the strafebot tokens that stand as the pin, in a run or in a ground node (a jump's
// wrap and restore), the ambient state of SEdit::d.
// - A jump (node is its airborne node, ground node or wait after landing). run: its take-off run as its
//   row shows it, in order: a key for this jump only (a hold-on with a release among its landing
//   releases, paired as eEditDeleteJump pairs them) as its hold name, any other press as '+' and its
//   hold name (it holds on), a function token (yaw, pitch, yawspeed, ...) by its canonical text.
//   items: its ground node's items as its row shows them, other than the paired releases, with their own
//   bytes. Its strafebot state in force on its take-off node (on 0 or 1, side 0 auto, 1 left, 2 right;
//   -1 where it runs with the ambient state) and its wait after landing (-1 none). JumpCopyEdit is the
//   eEditInsertJump that puts it after node a; the paired releases are written in the order of their keys.
// - An ordinary node (not 0): its wait token, the tokens it runs before a take-off run (the user's
//   strafebot tokens among them), then the presses of that run that hold from there on (no release
//   among the jump's landing releases), each with its own bytes. eEditInsertNode of the wait, then
//   eEditAddItem of each token at the end of the new node, puts it after node a.
struct SRowCopy { bool jump; std::vector<std::string> run; int on, side; float after; std::string wait; std::vector<std::string> items; };   // run: a jump's only
bool CopyRow(const SDocument& doc, int node, SRowCopy& out);     // FALSE for node 0 and a node that does not exist
SEdit JumpCopyEdit(const SRowCopy& copy, int a, int d);

class CHistory {
public:
	CHistory() : m_group_depth(0), m_group_recorded(false) {}
	void Clear();
	void Record(const SDocument& before);          // call before a change; opens a new undo step unless a group is open
	void BeginGroup(); void EndGroup();            // every Record between them belongs to one step; the outer BeginGroup keeps the redo steps
	// Cancels the open group: its step, when it recorded one, is dropped, the redo steps are again those
	// of the outer BeginGroup, and no group is open any more. TRUE when the group had recorded a step
	// (the caller then puts back the document of the group's begin); FALSE without an open group.
	bool CancelGroup();
	bool Undo(SDocument& doc); bool Redo(SDocument& doc); bool CanUndo() const; bool CanRedo() const;
private:
	std::vector<SDocument> m_undo, m_redo;
	std::vector<SDocument> m_group_redo;           // the redo steps at the outer BeginGroup
	int m_group_depth;
	bool m_group_recorded;
};

}
