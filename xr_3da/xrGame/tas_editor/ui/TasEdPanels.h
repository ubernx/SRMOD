#pragma once

// The panels of the TAS editor's interface (spec 11, X3, X8): the layout, the top bar with the
// transport and the status chips, the outline, the main menu and the toasts. A panel is a free
// function that takes the frame's SFrameContext, draws with the toolkit and returns what the user
// did; the shell applies it to the model and the view state. Definitions are in TasEdLayout.inl,
// TasEdTopBar.inl, TasEdOutline.inl, TasEdMenu.inl, TasEdTimeline.inl, TasEdInspector.inl and
// TasEdPalette.inl (which needs TasEdInspector.inl). The inspector and the palette are the
// exception to "the shell applies it": they edit the document through IEditorModel::Apply.
//
// Panels draw into CContext::Draw() (menus and toasts into Overlay()) and keep what lasts between
// frames in this module (SPanelState: the drag of an outline row, the toasts that are shown, the
// menu's bookkeeping, the timeline's drags; and the timeline's caches of what it computed from the
// path). A program that runs several editors, or a test, clears them with ResetPanelState().

#include <string>
#include <vector>
#include "../core/TasEdModel.h"
#include "../core/TasEdNodeView.h"
#include "../core/TasEdViewState.h"
#include "../core/TasEdTimelineMath.h"
#include "../core/TasEdElements.h"
#include "TasUiWidgets.h"

namespace tased {

// What every panel of a frame needs. nodes are the rows of BuildNodeViews for the model's current
// document (rows, not nodes: identify a row by SNodeView::node).
struct SFrameContext { ui::CContext* c; IEditorModel* model; SViewState* view; std::vector<SNodeView>* nodes; };

// The rectangles of the panels, in device pixels. A panel that is not shown has an empty rectangle
// (no width or no height) and gives its space to the world; world is what is left between the panels,
// and toasts a band at the top of the world, centred on the screen (never narrower than kToastMinW:
// else at the bottom of the world, or across the screen under the top bar when the world is narrower).
struct SPanelRects { ui::SRect top_bar, outline, inspector, palette, timeline, world, toasts, stats; };
// Mockup geometry at the reference height, multiplied by scale: top bar 44 high across; outline 260
// wide at x 12, y 56; inspector 340 wide at the right (shown while something is selected); palette
// 108 high above the timeline, 8 above it as the mockup has it; timeline 126 high at the bottom (the mockup's 102 and room for the lanes' letters); gaps 12. The outline and inspector
// reach down to the palette, or to the timeline when the palette is hidden. SViewState::panels_hidden
// hides everything but the top bar. Nothing overlaps and nothing leaves the screen.
// The statistics drawer (SViewState::show_stats; stats): kStatsW wide (scaled, but never narrower
// than at the scale where its small font reaches kMinFontPx) at x 12, directly above the
// palette (or the timeline), at most kStatsH high; the outline ends kGap above it and is left out
// when less than kStatsOutlineMinH would remain. The drawer is narrowed so that kStatsWorldMinW of
// world stays beside it (and the inspector), and left out when narrower than kStatsMinW.
void LayoutPanels(float screen_w, float screen_h, float scale, const SViewState& view, bool something_selected, SPanelRects& out);
// The top bar's height at a draw scale: kTopBarH scaled, never lower than kTopBarMinH (what its
// tallest widget needs at the minimum font size). LayoutPanels and the main menu use it.
float TopBarHeight(float scale);

enum ETopBarAction { eTopNone = 0, eTopToStart, eTopStepBack, eTopPlayPause, eTopStepForward, eTopToEnd, eTopStop, eTopLoop, eTopVerify, eTopLiveRun, eTopSave, eTopUndo, eTopRedo, eTopMenu, eTopCycleSnap, eTopCycleCamera, eTopCycleSpeed };

// Where TopBar puts its widgets. A rectangle with no width is not shown. The bar never overlaps
// itself; when it is too narrow, things give way in this order, each only as far as needed: the
// small "10 ms tick · early start" text (tick_detail FALSE: the tick length "x1" stays beside the seconds); the name block, down to
// kTopBarNameMinW (the name gets an ellipsis, the level goes); the chips' reasons, the part after
// the state words, which are never cut; Snap and Camera become icon chips (icon_chips); the seconds
// of the read-out (tick_seconds FALSE); Stop and Loop move into the main menu (in_menu: the menu
// lists them first); the speed chip shows the number only (speed_number). After that widgets are
// left out from the right (redo first, the status chips later, the name and the transport after
// them, the menu button last). What is shortened has its full text in a tooltip.
struct STopBarRects {
	ui::SRect name, to_start, step_back, play, step_forward, to_end, stop, loop, speed, tick, prediction, verification;
	ui::SRect snap, camera, verify, live, save, undo, redo, menu;
	bool tick_detail;
	bool tick_seconds, icon_chips, in_menu, speed_number;
	ui::SRect warning;                 // the chip of the model's warnings; without width when there is none
};
void TopBarLayout(SFrameContext& f, const ui::SRect& r, STopBarRects& out);
ETopBarAction TopBar(SFrameContext& f, const ui::SRect& r);        // draws; returns the action clicked this frame. Does not change the model or the view state
// The chips' texts, colours and icons (eIconCount: no icon) as spec X3 gives them.
void PredictionChipText(const SStatusView& s, std::string& out_text, ui::Color& out_color, ui::EIcon& out_icon);
void VerifyChipText(const SStatusView& s, std::string& out_text, ui::Color& out_color, ui::EIcon& out_icon);
// The speed chip's text ("0.1x", "1x", "max"; speed 0 is as fast as possible) and the speed that
// a click on it asks for: 0.1, 0.25, 0.5, 1, 2, 4, max, and round to 0.1 again.
void SpeedChipText(float speed, std::string& out_text);
float NextPlaySpeed(float speed);

// Returns the node (SNodeView::node) of the row that was clicked, or -1. A drag of a row (not the
// start row) reorders: on the frame of the drop out_reorder_from is the dragged row's node and
// out_reorder_to the node of the row it was dropped after (they are eEditMoveNode's a and b
// unchanged), else both are -1. Moves that change nothing are not reported, nor is a drop outside
// the panel; Esc cancels a drag (and the release is no click then). The pointer's row sets
// SViewState::hot_node while the pointer is over the panel (-1 between rows); the panels do not
// reset it when the pointer is elsewhere: the shell sets it to -1 at the start of every frame.
int OutlinePanel(SFrameContext& f, const ui::SRect& r, int& out_reorder_from, int& out_reorder_to);

// The order of the items of the main menu is the order of this enum from eMenuResume to
// eMenuMainMenu. The values from eMenuStop on stand for the top bar's widgets: each is listed
// first, with its state, while the top bar leaves its widget out (snap, camera, speed, verify, live
// run, undo, redo, stop, loop, then the transport); Save is the menu's own item, dimmed while the
// script is read-only, as Undo and Redo are while the model cannot; Remove work range end is listed
// only while the model has one (IEditorModel::WorkEnd), and "Save over the outside change" follows Save
// only while the last save was refused for a change of the file outside the editor
// (IEditorModel::OutsideChanged). TopBarActionOf gives the bar's
// action of such an item (eMenuSave included), eTopNone for the others. eMenuExportScript opens the
// shell's export dialog (CEditorShell::ExportStep).
enum EMenuAction { eMenuNone = 0, eMenuResume, eMenuSave, eMenuSaveExit, eMenuExitNoSave, eMenuClearScript, eMenuSetWorkEnd, eMenuRemoveWorkEnd, eMenuDuplicateVariant, eMenuAssignSave, eMenuSettings, eMenuMainMenu,
                   eMenuStop, eMenuLoop, eMenuCycleSnap, eMenuCycleCamera, eMenuCycleSpeed, eMenuVerify, eMenuLiveRun, eMenuUndo, eMenuRedo,
                   eMenuToStart, eMenuStepBack, eMenuPlayPause, eMenuStepForward, eMenuToEnd,
                   eMenuPrediction,       // the prediction mode, frozen or live (plan 3 Task 9): listed before Settings
                   eMenuSaveOver,     // "Save over the outside change": after Save, only while IEditorModel::OutsideChanged
                   eMenuStopLiveRun,                        // the menu's first item while a live run is under way (IEditorModel::LiveRunning)
                   eMenuImportMarkers,   // "Import marker zones as gates" (plan 3 Task 24): after "Clear script (keep start)"
                   eMenuExportScript };   // "Export script": after Save (and after "Save over the outside change" while it is listed)
ETopBarAction TopBarActionOf(EMenuAction action);
// Draws the menu while SViewState::menu_open and returns the item chosen (the menu then closes).
// Below the top bar's menu button, at the right of the screen, a gap from its edge.
EMenuAction MainMenuPopup(SFrameContext& f);

// Pulls the model's toasts and shows each for 3 s (errors 6 s) after it slides in over kSlideSeconds.
// now is the real-time clock of SInput::time.
void ToastLayer(SFrameContext& f, const ui::SRect& area, double now);

// What the timeline reported this frame (TimelinePanel zeroes it first; pointer coordinates in the
// result are ticks, nodes are SNodeView::node values of rows).
// - seek: a click, or the release of a drag, on the body; seek_tick is a whole tick on the path.
// - scrubbing: the pointer is dragging on the body; the shell's ghost follows scrub_tick and the
//   model is not moved until the release (spec X11); the panel draws its playhead at scrub_tick.
// - pip_clicked: the node of a row whose pip was clicked, -1 otherwise.
// - pip_drag: the pip of pip_node (a plain row with a timer wait, waitPH or waitMS: nothing else can
//   be dragged) is being dragged; pip_delta_ticks is the pointer's distance from where the press began, in
//   whole ticks. pip_drag_ended: the release, with the final delta. It is up to the shell to
//   apply the delta live, as an interactive edit, or once at the end.
// - hover_tick: the tick under the pointer (whole, on the path) while it is over the panel, else -1.
//   place_tick: the same tick not clamped to the path (a tick past its end stays past it), -1 outside;
//   seek_place_tick: that tick where the seek (the click) was made. They are what placing an element asks
//   about (PlaceAtTickEdits): a tick beyond the end of a path that still grows is beyond its front.
// - work_end_changed: the flag of the work range's end was dragged (work_end is the new tick) or
//   removed with a double click (work_end is UINT_MAX).
// - advance_clicked: "Run live past this" on the horizon marker of an item horizon was clicked.
struct STimelineResult { bool seek; unsigned seek_tick; bool scrubbing; unsigned scrub_tick; int pip_clicked; bool pip_drag; int pip_node; int pip_delta_ticks; bool pip_drag_ended; int hover_tick; int place_tick; int seek_place_tick;
                         bool work_end_changed; unsigned work_end; bool advance_clicked; };
// The timeline draws the view's first tick and visible ticks (SViewState::timeline_first_tick and
// timeline_ticks_visible, which it also changes: the wheel zooms around the pointer, a middle drag
// pans) and reads the model: samples, live samples, SimulatedTo, the status, the playhead, the work
// end and the document's node states. Left press and release on the body, also on the ruler, seek.
// Drawn as the mockup has it: ruler, grid, air spans, speed graph, pips, four lanes, playhead.
// The view is held against the longest path shown in this session (SPanelState::tl_extent: a path
// cut for a re-simulation leaves the view where it is; it comes down when a prediction ran to the
// script's end), with as much room again behind a work range's end that stops the path; the work
// end's flag is dragged to any tick, also beyond the path's last sample.
void TimelinePanel(SFrameContext& f, const ui::SRect& r, STimelineResult& out);
// The map the timeline draws with (the pads at both sides included), for the shell's use.
STimelineMap TimelineMapOf(const ui::SRect& r, float scale, const SViewState& view);
// The lanes at the bottom of the timeline (spec X8): the first three derived from the document's node
// states and the ticks of the nodes: from..to are ticks (to exclusive), a span is where the value holds
// and value is never 0. Keys: bit 1 W, 2 A, 4 S, 8 D held. Jump: 1. Strafebot: 1 auto, 2 left, 3 right,
// the state the script runs with (where no token decides it, the model's ambient state). The throws
// lane (design 2026-11-27-tas-fire-zoom-prediction, 5.4) comes from the model's throws instead, one span
// per throw from its sample index to its flight's end_index inclusive (to = end_index + 1), in the order
// of IEditorModel::ThrowAt; value is the throw's position there plus 1, so that the span finds its record
// (a grenade's fuse can outlast a bolt thrown after it: the spans of this lane may overlap).
enum ETimelineLane { eLaneKeys = 0, eLaneJump, eLaneStrafebot, eLaneThrows, eLaneCount };
// ambient (the strafebot lane): no token decides the state there, the model's ambient state does
// (IEditorModel::AmbientStrafebot, as the inspector and the outline show it; nothing while it is
// unknown); the span's tooltip says so.
struct STimelineSpan { unsigned from, to, value; bool ambient; };
void TimelineLaneSpans(const IEditorModel& model, ETimelineLane lane, std::vector<STimelineSpan>& out);
void TimelineSpanText(ETimelineLane lane, unsigned value, std::string& out);      // "W D", "R"; empty for the jump and throws lanes
// The tooltip of a throw (design 5.4): "grenade_f1 thrown at tick A (force F) · explodes at tick B · fuse 2.5 s",
// "bolt thrown at tick A · lands at tick B", a cut flight "... · in flight at the prediction's end" (UTF-8, as the core's strings are).
void TimelineThrowText(const SThrowView& t, std::string& out);

// Windows-1251 text for the toolkit from the UTF-8 that the core's strings are in (the middle dot,
// the ellipsis and Cyrillic letters; characters the code page lacks become '?').
void Utf8ToCp1251(const std::string& in, std::string& out);
// The reverse: UTF-8 for the document from the toolkit's Windows-1251 (every text a panel sends to an
// edit goes through it; codes Utf8ToCp1251 does not produce become '?').
void Cp1251ToUtf8(const std::string& in, std::string& out);
// TRUE when utf8 comes back unchanged through Utf8ToCp1251 and Cp1251ToUtf8: a text that does not
// is shown but never written back from a field (it would lose its other characters).
bool Cp1251Keeps(const std::string& utf8);

// A tile of the palette that is being dragged (spec 11.3, X5). active from the frame the pointer has
// moved more than kPaletteDragStart from the press (start_x, start_y) and up to the frame of the
// release inclusive: in that frame SInput::released[0] is TRUE and whoever is under the pointer takes
// the drop (the inspector, the outline, the timeline, the world); PalettePanel clears it the frame after.
struct SDragPayload { bool active; int element_id; float start_x, start_y; };
// The tabs with their category colours, a hint at the right, the tiles of the tab (a small mark on
// the tiles that end prediction) and, on the Macros tab, the option strip bound to SViewState
// (jump_keys, jump_side, jump_keys_this_jump_only). A single click arms the tile in the view state
// (spec X5; Shift-click arms it stickily, a click on the armed tile, Esc or the right button
// disarms); a double click applies the element to the first selected node at once
// (ApplyElementOnNode) and reports it in out_double_clicked_element (-1 on every other frame); a
// press that moves on starts a drag, drawn in the overlay layer under the pointer. The shell places
// an armed or dragged element on what it is released over.
void PalettePanel(SFrameContext& f, const ui::SRect& r, SDragPayload& drag, int& out_double_clicked_element);
// The selected row (the first of SViewState::selected_nodes, a row's node value): heading, the
// trigger's fields (or a jump's ticks after landing), its items as chips, the key pad, the yaw dial
// with its step buttons and pitch, yaw speed and pitch speed, the strafebot control, the label and
// four numbers from the path. Edits go through IEditorModel::Apply; a drag of a number or of the dial
// is one undo step (BeginEditGroup .. EndEditGroup) with SetInteractive on while it lasts. Nothing
// is drawn when nothing is selected. A read-only document shows its reason and changes nothing.
// drag: a tile of the palette released over the panel is placed on the row's node, and a trigger
// released over the trigger's row (heading and fields) replaces the node's wait.
void InspectorPanel(SFrameContext& f, const ui::SRect& r, const SDragPayload* drag = 0);
// Applies the edits of one placement in order, in one edit group; when the document refuses one,
// nothing changes and its error is shown as a toast. TRUE when everything was applied.
bool ApplyPanelEdits(SFrameContext& f, const std::vector<SEdit>& edits);
// The edits of an element's placement, applied as ApplyPanelEdits does. Returns the node value of
// the row to select (spec X5: the new node's row, or the new jump's row; PlacementResult), -1 when
// the placement was applied and adds no row, -2 when it was refused. The panel that placed it sets
// SViewState::selected_nodes from it. When the placement adds an item whose text the user writes
// (ItemIsFreeText), the inspector opens that item's chip as a focused text field; when that
// placement adds no row, the result is the row whose chips (ViewItems) hold the item (a yaw placed
// on the plain row of a take-off node is an item of the jump's row), so that the field is shown.
int ApplyElementEdits(SFrameContext& f, const std::vector<SEdit>& edits);
// ElementEditsOnNode with the view's option strip and the model's ambient strafebot state, applied
// with ApplyElementEdits (same result). A jump placed on the start gets its lead (StartJumpEdits) and
// says so in a toast (kStartJumpLeadText).
int ApplyElementOnNode(SFrameContext& f, int element_id, int node);
// A jump element (Jump, Strafe jump, Jump chain) placed after the start, in the early start: a key
// pressed on the start tick is lost there (the play test's P7: the jump never takes off, and the
// actor cannot leave the ground before the precache is over anyway), so a timer of
// kStartJumpLeadTicks is put after the start first and the jump takes off after it; the replay
// outside the editor runs the same. TRUE and the edits when that applies, else FALSE.
const int kStartJumpLeadTicks = 1;
extern const char* const kStartJumpLeadText;
// The toast of the Ruler tile dropped on a row (the outline or the inspector): it is view state, used
// by an armed click in the world, and edits no row.
extern const char* const kRulerPlaceText;
bool StartJumpEdits(const IEditorModel& model, const SViewState& view, int element_id, int node, std::vector<SEdit>& out);
// The yaw() that the look controls of a row edit (the shell's yaw keys, the inspector's dial and step
// buttons): the last yaw() of the node whose items they edit, the row's node for a plain row and the
// take-off node for a jump row. A yaw() added to a plain row whose node a jump takes off from stands in
// front of the take-off run (an item of the jump's row): it is still this one. -1 when there is none.
int RowYawItem(const SDocument& doc, const SNodeView& row);
// What one tick is in a timer's count (a pip's drag, the timer keys, the inspector's minus and plus):
// the tick's milliseconds (rounded) for waitMS, its steps (the lockstep, at least 1) for waitPH, 1 for
// anything else.
float TimerTickCount(const IEditorModel& model, int opcode);
// Shows a toast (kind as IEditorModel::TakeToast) from UTF-8 text, on SInput::time.
void PanelToast(SFrameContext& f, const std::string& text_utf8, int kind);

// Forgets the drag of an outline row, the toasts that are shown, the menu bookkeeping, the timeline's drags
// and what the inspector and the palette keep (an open edit group is forgotten, not closed).
void ResetPanelState();

// The statistics drawer (spec 13, X14, X15; TasEdStatsPanel.inl, which needs core/TasEdStats.inl).
// Tabs Summary, Nodes, Jumps, Reference and Compare (SPanelState::st_tab):
// - Summary: big numbers: time to the end, time to the level changer ("about" until a live run
//   reached it, then the live trigger tick), path length, average and top speed, jumps, air time;
//   these up to the program's finish (IEditorModel::FinishTick), over all samples when it did not
//   finish, the path length's note saying which ("to the end", "to the horizon", "so far").
// - Nodes and Jumps: scrolling tables of the rows (rows, not nodes) and of the jump rows; a click on
//   a row selects it (SViewState::selected_nodes) and seeks the model to its tick.
// - Reference: the reference path of [editor] (its length, the actual path's length between its
//   ends, their ratio), the splits and the ruler.
// - Compare: a picker of the level's other projects (IEditorModel::ProjectKey) and of the snapshots
//   taken in this session ("Snapshot current path"); then the split times of both paths with the
//   difference in green (this path ahead) or red (behind) and the end row, numbers aligned on the
//   decimal point. The end row is the level changer when both paths touch one, else each path's
//   finish (FinishTick, CompareFinishTick, a snapshot's own): "no end" for a path without one, its
//   difference a dash without a colour. When the starts differ, the sentence "These two paths start from different
//   states" replaces the table, and the lead lane, the trail and the ghost of the other path are not
//   drawn.
enum EStatsTab { eStatsSummary = 0, eStatsNodes, eStatsJumps, eStatsReference, eStatsCompare, eStatsTabCount };
void StatsPanel(SFrameContext& f, const ui::SRect& r);
// Keeps the comparison up to date (the shell calls it every frame before the world layer and the
// timeline, whether the drawer is shown or not): takes over a path the model loaded, drops it when
// the model cleared it, decides comparability by the start hashes and computes the lead curve (cached
// by the path's revision and sample count and the comparison's generation).
void UpdateComparison(SFrameContext& f);
// TRUE while a comparison is loaded and comparable: the timeline draws the lead lane, the world layer
// the other path's trail and, during play, its ghost (both read SPanelState::cmp_path and cmp_lead).
bool ComparisonShown();
// The lead lane inside a timeline drawn in r at a draw scale: kStatsLeadH high, kStatsLeadGap above
// the keys lane, across the timeline's map (TimelineMapOf). Defined in TasEdTimeline.inl.
ui::SRect TimelineLeadRect(const ui::SRect& r, float scale, const SViewState& view);
// The lanes of a timeline drawn in r at a draw scale, by ETimelineLane, across the timeline's map: from
// the bottom (kTimelineLaneBottom above r's bottom) the throws lane and the jump lane kTimelineLaneH high
// (at least a pixel), the strafebot and keys lanes kTimelineLaneTallH, kTimelineLaneGap apart, in the
// order throws, strafebot, jump, keys. The panel and TimelineLeadRect both take them from here.
void TimelineLaneRects(const ui::SRect& r, float scale, const SViewState& view, ui::SRect out[eLaneCount]);

// What the panels keep between frames (see the top of this file); only the panels' .inl files use it.
struct SPanelState {
	bool drag_active; int drag_node; float drag_x, drag_y; bool drag_moved;               // the outline row that is pressed
	bool drag_cancelled;                                                                  // Esc ended it: the release does nothing
	std::vector<std::string> toast_texts; std::vector<ui::Color> toast_dots; std::vector<double> toast_started; std::vector<float> toast_stay;
	bool script_text_clicked;                                                             // the outline's caption button was clicked: the shell opens the script text window (and clears this)
	bool menu_closed_by_press;                                                            // a press outside closed the menu: the release on its button must not reopen it
	bool menu_transport; bool menu_loop_on;                                               // the top bar has moved Stop and Loop into the menu this frame; whether the loop is on
	unsigned menu_left_out; std::string menu_snap, menu_camera, menu_speed;               // bits (1 << ETopBarAction) of the widgets the bar left out this frame; the states the menu shows
	std::string menu_prediction;                                                          // "Prediction: frozen" or "Prediction: live", the menu's entry of the mode (set by the top bar)
	bool menu_playing, menu_can_undo, menu_can_redo, menu_read_only;                      // Save is dimmed while the script is read-only
	bool tl_scrub; unsigned tl_scrub_tick;                                                // the timeline's body is pressed (dragging a scrub)
	bool tl_pan; float tl_pan_x;                                                          // a middle drag pans the timeline
	bool tl_pip_down; int tl_pip_node; bool tl_pip_moved;                                 // a pip is pressed (of this node), and whether the pointer moved far enough to drag it
	bool tl_flag_down, tl_flag_moved; float tl_flag_grab;                                 // the work end's flag is pressed, was moved, and the pointer's distance from the flag's pole at the press
	int tl_pip_tick, tl_pip_delta; bool tl_pip_draggable; unsigned tl_flag_tick;           // the pressed pip's tick and kind at the press, the last delta; the flag's last tick
	unsigned tl_generation;                                                               // ResetPanelState counts it up: the timeline's caches are rebuilt
	bool tl_seen; unsigned tl_seen_playhead;                                              // the playhead of the last frame: the timeline scrolls to it when it moves
	float tl_extent;                                                                      // the longest path the timeline has shown (its view is held against it; see TimelinePanel)
	// Inspector: an open edit group of a drag, a button that repeats while held, a chip that is pressed
	// (dragged to reorder), the height of the content last frame (for its scrolling).
	bool ins_group_open; ui::Id ins_repeat_id; double ins_repeat_next;
	bool ins_chip_down; int ins_chip_item; float ins_chip_x, ins_chip_y; bool ins_chip_moved;
	float ins_content_h;
	// What the inspector drew last frame (empty when not shown): the trigger's row, the yaw step buttons
	// (-1, -0.1, +0.1, +1), the keys (W, A, S, D, Crouch, Walk, Autosprint, Jump hold, Lean left, Lean
	// right), the fields of a gate (x, y, z, length, height, gate yaw, width, pitch), the count's buttons.
	ui::SRect ins_trigger, ins_yaw_step[4], ins_keys[10], ins_fields[8], ins_count_minus, ins_count_plus;
	ui::SRect ins_dial, ins_label, ins_strafebot, ins_add_wait, ins_look[3];           // the dial, the label field, the strafebot control, "add wait", pitch / yaw speed / pitch speed
	int ins_strafebot_shown;               // the segment the strafebot switch shows as chosen (0 Off, 1 Auto, 2 Left, 3 Right), -1 when none is drawn
	ui::SRect ins_convert;                 // the Convert button of a gate or a timer (spec 11.4, plan 3 Task 24), empty when none
	ui::SRect ins_notice;                  // the banner that names the first unvouched tick's reason (plan 3 Task 24), empty when none
	std::vector<ui::SRect> ins_chip_rects; std::vector<int> ins_chip_items;             // the chips drawn last frame and their items
	// The controls of a lift row drawn last frame (design 2026-11-21-tas-elevator, 9): widget names ("lift key F",
	// "lift cap on", "lift cap", ...) and their rectangles, in drawing order; empty for any other row.
	std::vector<std::string> ins_lift_names; std::vector<ui::SRect> ins_lift_rects;
	bool ins_group_refused;                                                             // the open drag group has shown its refusal toast
	// The chip of item ins_edit_item is a text field (spec 11.3 free text) holding ins_edit_text
	// (Windows-1251) while the document is at revision ins_edit_revision; ins_edit_focus: focus it on
	// the next draw. -1: none.
	int ins_edit_item; std::string ins_edit_text; unsigned ins_edit_revision; bool ins_edit_focus;
	// Palette: each tab's scroll, the tile whose double click is being released, whether the press on a
	// tile became a drag, whether Shift was down at that press (it counts for the click's release too,
	// the play test's P27), and the tiles drawn last frame with their element ids.
	float pal_scroll[eTabCount]; ui::Id pal_double_id; bool pal_dragged, pal_press_shift;
	bool pal_right_down; float pal_right_x, pal_right_y; bool pal_right_moved;           // a right press: disarms on its release when it did not move (not a look around)
	std::vector<ui::SRect> pal_tile_rects; std::vector<int> pal_tile_ids;
	// Statistics drawer: the tab, the rows of the tables drawn last frame (rects and row nodes).
	int st_tab; std::vector<ui::SRect> st_row_rects; std::vector<int> st_row_nodes;
	// Snapshots of the current path taken in this session (Compare), with their names and start hashes.
	// They live only here: they are dropped when the session closes (ResetPanelState on Attach).
	std::vector<CPath> st_snapshots; std::vector<std::string> st_snapshot_names; std::vector<unsigned> st_snapshot_hashes;
	std::vector<int> st_snapshot_finishes;                                              // each snapshot's finish (IEditorModel::FinishTick when it was taken), -1 none
	// The comparison: cmp_source -1 none, 0 a project the model loaded (its path copied into cmp_path),
	// 1 the snapshot cmp_snapshot; cmp_generation counts every change of cmp_path. cmp_lead: the lead
	// curve per tick of the current path (LeadCurve, current path as a), empty while not comparable:
	// the values done so far of the lead job over the drawer's copy of the path (UpdateComparison), a
	// prefix of the ticks. cmp_lead_valid: the job is complete, cmp_lead holds every tick.
	// cmp_finish: the compared path's finish (IEditorModel::CompareFinishTick, or the snapshot's), -1 none.
	int cmp_source, cmp_snapshot; CPath cmp_path; std::string cmp_name; unsigned cmp_hash; bool cmp_comparable; unsigned cmp_generation; int cmp_finish;
	std::vector<float> cmp_lead; bool cmp_lead_valid;
};
SPanelState& PanelState();

}
