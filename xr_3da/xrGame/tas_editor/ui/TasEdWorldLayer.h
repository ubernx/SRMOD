#pragma once

// The world layer of the TAS editor (spec 11.4, 12, W6, X5, X7, X8, X13, X14, X15): what is drawn
// into the game world (the trail, node discs with badges, gates, jump marks, the intent ray, level
// changers, splits and reference points, the ghost) and what the pointer does there (selecting,
// moving gates with their handles, the world dial, Alt gestures, placing palette elements).
// Definitions are in TasEdWorldLayer.inl and TasEdGizmo.inl (compiled after it, after
// TasEdInspector.inl, core/TasEdElements.inl and TasEdWorldDraw.inl).
//
// The 3D parts go into a CWorldDrawList in world space; the parts of constant screen size (discs,
// badges, labels, handles, the tooltip and the bubble) into f.c->Draw() (tooltip and bubble into
// f.c->Overlay()), clipped to the world's rectangle. Edits go through IEditorModel::Apply; every
// drag is one edit group with SetInteractive on while it lasts. Rows are identified by
// SNodeView::node, as everywhere (core/TasEdNodeView.h).
//
// The trail (spec 12, U3): a ribbon through SSample::pos of every sample, culled outside the view
// and thinned so that consecutive points are at least kWorldMinStepPx apart on the screen. One
// stretch between two kept points costs a halo of two quads (soft towards its sides), the core in
// the see-through pass and the core in the depth-tested pass (6 vertices each), plus 6 for every
// edge drawn along it (the bot's ticks, unvouched, verified). When the kept points would cost more
// than kWorldTrailBudget vertices the spacing grows until they fit; the live path of a run that
// differs takes a third of the budget, the predicted path the rest.

#include <string>
#include <vector>
#include "TasEdPanels.h"
#include "TasEdWorldDraw.h"

namespace tased {

struct SWorldFrame { SMat4 view, proj; SVec eye, right, up; float screen_w, screen_h; ui::SRect world_rect; };
// clicked_node: the row (SNodeView::node) a click selected this frame, else -1; clicked_empty: a
// click on nothing; hover_tick: the sample under the pointer (-1 when none); dragging: a handle, the
// dial or an Alt drag is being dragged; focus: a click on a disc that stands for several rows asks
// the camera to frame them (CEditorCamera::Focus(focus_center, focus_radius)) so they come apart.
struct SWorldResult { int clicked_node; bool clicked_empty; int hover_tick; bool dragging; bool focus; float focus_center[3]; float focus_radius; };
// Fills the 3D list and draws the screen-space parts (node discs, labels, handles, ghost tooltip)
// into f.c->Draw(); handles picking and gizmo drags through f.model->Apply. Call it between
// BeginFrame and EndFrame of the context, before the panels: the world takes the pointer when it
// is inside frame.world_rect and the context's MouseTaken() is FALSE.
void BuildWorld(SFrameContext& f, const SWorldFrame& frame, IWorldQuery& query, const SDragPayload& drag, CWorldDrawList& out_3d, SWorldResult& out);

// One insertion for every way of putting an element on a tick of the path (spec X5): a palette tile
// dropped on the trail or the timeline, an armed tile clicked on either, the keys T and Y.
// - The element goes after the last node whose wait resolved at or before the tick (a tick on which a
//   node resolves, such as a gate's own, puts it after that node).
// - A tick from a jump's take-off up to the tick its ground() resolves on is in the jump's air (the
//   ticks before its airborne() resolves count as the first tick after it): a timer, or a gate with
//   anything but a jump on it, goes into the jump (into_jump: eEditInsertNode with b = 1 after its
//   airborne node, between its -jump and its ground()), at the latest kPlaceGateLeadTicks before the
//   landing. It resolves there, and the landing and every later node keep their ticks; the jump is
//   then no compound any more (its items are single rows) and the caller shows kPlaceIntoJumpText.
//   A tick from the landing up to the end of the wait after landing (a timer, or a gate with anything
//   but a jump on it) splits that wait (into_wait: eEditInsertNode with b = 2 after the jump's ground
//   node, c = 2, value = the steps of the ticks the new wait costs): the new wait takes those ticks of the wait
//   after landing, so that the sum of the ticks stays and the next take-off of a chain keeps its tick.
//   A wait costs at least one tick, also a gate the actor is inside of, so a wait after landing of one
//   tick cannot be split. The jump stays a compound. A jump, an airborne(), ground() or loading-stage
//   wait on such a tick goes after the jump (after_jump): the tick becomes the one the jump's last wait
//   resolved on (a jump that takes off there, as in a chain of bunny hops, then waits for the new
//   gate). A timer or a gate on the air of a jump too short for a wait in it, or on a wait after
//   landing of one tick, goes after the jump only when a timer right after the jump gives up the tick
//   it costs; else nothing is placed (refused: it would move everything after it). Nothing is put
//   before a take-off (that would hold the jump back).
// - wait_from is the tick on which the new wait begins (the tick the node it follows resolved on).
//   A gate stands across the path at the sample of tick (the zone ElementEditsInWorld writes: the
//   shape of the gate before it, pitch 0), at the earliest kPlaceGateLeadTicks after wait_from, so
//   that its wait begins before the actor reaches it and it resolves there. A timer counts from
//   wait_from to the tick (at least 1), and a following timer of the same kind keeps its tick (X5).
// - A gate that follows keeps resolving: when the new wait would resolve less than
//   kPlaceGateLeadTicks before the tick of the gate after it, the element goes after that gate.
// - Any other element than a wait is placed on a new gate there (ElementEditsInWorld).
// - Nothing is placed where the present run's samples and node ticks do not hold (the requested
//   tick at or beyond SimulatedTo(), before it is clamped to the path: its samples belong to an older
//   text or are not there yet, and the nodes' ticks are not known; a tick past the end of a complete
//   path is its last sample), nor, while the model is simulating, on a tick at or after the take-off
//   of a jump whose later waits have not resolved yet (the front is inside that jump): pending is then
//   TRUE, and the caller shows kPlacePendingText (kPlaceStoppedText when nothing simulates: stopped, a work range
//   that ends before the tick). Placed against the ticks of the text before an
//   edit, a gate went where the actor had already passed (the play test's P1, P20).
// select_node and select_jump: the row to select afterwards. FALSE without a path, while pending,
// or for the Ruler. Split and Reference point insert no node: they stand at the tick's sample.
const int kPlaceGateLeadTicks = 1;
// May an element be placed on this tick now (see above: the tick at or beyond SimulatedTo(), or beyond
// the end of a path that still grows, may not)? Every way of placing asks this with the tick under the
// pointer as it is, before any clamp to the path; PlaceAtTickEdits asks it first.
bool TickIsPlaceable(const IEditorModel& m, int tick);
extern const char* const kPlacePendingText;
extern const char* const kPlaceStoppedText;
extern const char* const kPlaceIntoJumpText;
// The texts of a refused placing (STickPlace::refused): a wait that would move everything after it.
extern const char* const kPlaceShortAirText;
extern const char* const kPlaceShortWaitText;
// A waitPH counts physics steps, ceil(n / L) ticks at a tick length of L steps (Info's lockstep; Task 20
// of plan 2): a placing writes and splits its counts in steps (ticks times L). A rest of any count keeps
// the ticks of what follows (ceil((n - c L) / L) = ceil(n / L) - c), so no placing is refused for it.
// refused: nothing is placed because the element cannot go there without moving what follows (a timer, or
// a gate with anything but a jump on it, on the air of a jump too short for a wait in its air, or on a
// jump's wait after landing of one tick, where the wait after the jump is no timer that gives up the tick):
// the toast's text (kPlaceShortAirText, kPlaceShortWaitText), shown as a warning; 0 otherwise.
struct STickPlace { std::vector<SEdit> edits; int after; int tick; int wait_from; bool after_jump; bool into_jump; bool into_wait; bool gate; bool pending; bool stopped; const char* refused; tasg::SZone zone; int select_node; bool select_jump; };
bool PlaceAtTickEdits(const IEditorModel& m, const SViewState& view, int element, int tick, STickPlace& out);
// The edits that go before the removal (delete, or a move out) of the nodes `removed` and give the ticks of each
// removed gate to the timer wait that follows it, so that nothing after it changes its tick (CostGivenBackEdits).
// FALSE, with nothing added, while a tick the gift needs is not simulated yet: the removal is then refused with
// kPlacePendingText (kPlaceStoppedText when *out_stopped).
bool CostGivenBackEdits(const IEditorModel& m, const std::vector<int>& removed, std::vector<SEdit>& out, bool* out_stopped = 0);

// The badges next to a row's disc (spec X8), in the order of the row's items: keys pressed or
// released (W, A, S, D and short names of the other holds), a yaw mark (icon eIconLook), a jump
// mark (icon eIconJump; a jump row has it first) and the bot side (L, R, auto) of strafebot
// tokens and of a strafed jump. At most kWorldBadgeMax; when there are more, the last one is "+n".
struct SWorldBadge { std::string text; ui::EIcon icon; ui::Color color; bool released; };    // icon eIconCount: text only
void NodeBadges(const IEditorModel& model, const SNodeView& row, std::vector<SWorldBadge>& out);

// What the world layer keeps between frames, and what it drew last frame (tests and the shell read
// it; only the world layer's .inl files change it).
enum EWorldDrag { eWorldDragNone = 0, eWorldDragClick, eWorldDragMove, eWorldDragLift, eWorldDragTurn, eWorldDragFace, eWorldDragDial, eWorldDragAlt };
struct SWorldHandles {
	bool gate; int gate_item;                         // a selected gate has handles; its zone wait item (-1 the start zone)
	float move[2], lift[2], turn[2], face[4][2];      // screen positions: move (the gate's base centre, moved out of a disc that covers it), vertical, yaw ring, faces +length -length height +width
	bool dial; int dial_item; float dial_center[2], dial_knob[2];     // the world dial of the selected row's yaw item
	float dial_tag[4];                                                // the dial's value tag: x0, y0, x1, y1
};
// The index of a path, built once per path revision (the cost rule of spec U3: the work of a frame
// does not grow with the path's length): the path length from sample 0 per sample, how many samples
// before each one touched a wall or were steered by the bot (walls[i], bots[i]: of the samples 0 to
// i - 1; count + 1 entries), and for each chunk of kWorldChunkSamples samples (and the first sample
// of the next chunk) its bounding box and its length along the path.
// A live path that only grows is indexed by appending: only its last, open chunk and the new chunks
// are touched (first and last: its first and its last indexed sample, which tell a new run from a
// grown one; runs counts the builds from sample 0, so that what is kept per run starts again).
// first_notice: the first indexed sample whose notices have kNoticeLevelChanger, -1 none (the tick the
// statistics take as the contact with a level changer, SSummary::finish_tick).
struct SWorldPathIndex {
	bool built; unsigned revision; size_t count; SVec first, last; unsigned runs; int first_notice;
	std::vector<float> arc; std::vector<unsigned> walls, bots;
	std::vector<SVec> chunk_lo, chunk_hi; std::vector<float> chunk_len;
	std::vector<SNoticeMark> marks; SNoticeScan scan;       // the path's notice marks (NoticeMarksAdd), made in the same pass
};
// A sample of the trail projected in this frame (each used sample is read and projected once): its
// tick, place, screen point and depth, horizontal speed; ok: in front of the camera; in: inside the
// view with its cull margin; gap: the samples before it were not projected (a culled chunk lies
// between it and the point before it in the list).
struct SWorldTrailPoint { unsigned tick; SVec pos; float x, y, depth, speed; unsigned char ok, in, gap, air; };     // air: the sample is airborne
// What a drag notes of a sample of the path at its press: place, velocity and look (as SSample has them).
struct SWorldNotedSample { float pos[3], vel[3], yaw; };
// What the world layer reads of the document for a row (by its node), found once per document
// revision: the row's yaw() item and value, its gate, its badges.
struct SWorldRowFacts { bool yaw_known, gate_known, badges_known; int yaw_item; float yaw; bool has_gate; int gate_item; tasg::SZone zone; std::vector<SWorldBadge> badges; };
// A jump's pill (by row index), found once per path revision and row (take-off and landing tick):
// the take-off, apex and landing places; text (Windows-1251) is built the first frame its pill is
// in view (text_built).
struct SWorldJumpPill { int tick, landing; unsigned revision; bool known, text_built; SVec takeoff, apex, land; float length, peak; std::string text; };
// One shape of a level changer: a box, or a sphere (sphere, radius) whose box is the cube around it.
struct SWorldChangerShape { SBox box; bool sphere; float radius; };
// A level changer (by index), read once per changer set: its shapes as the game tests them, the
// largest of them (by volume; the label stands above it while the contact is not at this changer)
// and its label "to <destination>" (Windows-1251); the time of the contact (finish: "reached about
// <s> s", "reached <s> s", "reached at the start") is built again only when the contact's tick or its
// kind changes (enter, live).
struct SWorldChangerView { std::vector<SWorldChangerShape> shapes; int largest; std::string to; int enter; bool live, at_start, finish_built; std::string finish; };
// A thrown projectile (by its position in IEditorModel::ThrowAt; design 2026-11-27-tas-fire-zoom-prediction,
// 5.4): its record and flight as last read, the box of its flight's points (the view culls it) and its
// end's pill (Windows-1251: "F1 · explodes at tick N", "bolt · lands at tick N"), made again only when
// the record or the flight changes, not with the path revision (every pushed sample changes that).
struct SWorldThrowView { SThrowView view; SVec lo, hi; std::string pill; };
struct SWorldState {
	int drag; float press_x, press_y; bool moved; bool group_open; bool press_shift;
	// The camera of the press: a handle drag projects the pointer with it, not with the camera of each
	// frame, which a re-simulation of the drag's own change moves (the follow camera aims at the path).
	// The value is then a function of the pointer alone: one pointer move is one change.
	SWorldFrame press_frame;
	int drag_item, drag_row, drag_face; tasg::SZone zone_start; float value_start, angle_start, param_start; SVec grab_offset;
	// What a drag reads from the path, noted at its press (Task 20 of plan 2, G2-I1): the session applies a
	// drag's text at the start of the next frame and cuts the path at the changed tick until that frame's
	// ticks have run, and the path behind a dragged gate is a function of the gate's place. drag_center: the
	// dragged row's place for the world dial and the Alt drag (drag_center_known; the dial, the row's disc and
	// its intent ray are drawn from it while the drag lasts); for the move handle's path snap the trail
	// projected at the press (drag_trail, with the camera of the press, which the drag projects with) and the
	// samples of its stretch with a margin (drag_samples, the first of them tick drag_samples_from).
	SVec drag_center; bool drag_center_known;
	std::vector<SWorldTrailPoint> drag_trail; std::vector<SWorldNotedSample> drag_samples; size_t drag_samples_from;
	float bubble_jump_m; int bubble_landing, bubble_last; bool bubble_jump;         // the path when a yaw drag began (X7)
	int placed_node; double placed_time;                                             // the pop of a newly placed node (X13)
	unsigned last_playhead; std::vector<int> ring_ticks; std::vector<double> ring_started;   // rings spreading from landing marks
	SWorldHandles handles;
	// The selected gate's move handle as DrawGizmos last placed it (moved out of a disc): the dial's tag
	// avoids it, and GizmoKeepOut and GizmoObstacles place the tag as DrawGizmos does. gizmo_base_node:
	// the row node it belongs to, -1 none.
	int gizmo_base_node; float gizmo_base[2];
	// The discs drawn (spec X8): rows whose discs would cover each other form a group; up to three
	// stand side by side with a leader line to their samples, more become one disc with their count
	// at the first row's sample. Per disc: its row node (the group's first), screen centre, the screen
	// point of its sample, how many rows it stands for, and where its rows start in disc_group.
	std::vector<int> disc_nodes; std::vector<float> disc_xy, disc_anchor; std::vector<int> disc_count, disc_group_from, disc_group;
	std::vector<float> trail_xy; std::vector<int> trail_runs;                        // the predicted trail's kept points (x, y) and where each run starts in them
	size_t trail_vertices;                                                           // vertices of every trail ribbon and edge
	size_t trail_dots;                                                               // the per-tick dots drawn (the camera is close)
	int ghost_tick, ghost_playhead_tick;                                             // where ghosts were drawn, -1 none
	int compare_ghost_tick;                                                          // the compared path's ghost during play (its tick), -1 none
	// The index of each path ([0] predicted: its revision is PathRevision, [1] live: its sample count)
	// and the samples of each projected this frame (chunks outside the view culled, a stride per
	// chunk from its distance; the buffers keep their memory from frame to frame). The flow dashes
	// stand at the path length minus flow_phase, which adds the actor's speed at the playhead times
	// each frame's time (flow_time: the last frame's clock).
	SWorldPathIndex path_index[2];
	std::vector<SWorldTrailPoint> trail_points[2];
	std::vector<unsigned> trail_stride; std::vector<int> trail_kept, trail_run_starts;    // scratch of the trail
	float flow_phase; double flow_time;
	// The contact with a level changer, as the statistics show it (ChangerContact of the predicted path's
	// first notice and the live run's end at a changer, Task 20 of plan 2): its tick (-1 none), whether it
	// is the live run's, whether it is at the start (SChangerContact::at_start), and the changer it is at
	// (changer_contact_at: the changer whose nearest shape is nearest to the contact's sample, -1 none;
	// changer_contact_shape: that shape, -1 none), found again when the contact or the changers' views change.
	int changer_contact_tick; bool changer_contact_live, changer_contact_at_start; int changer_contact_at, changer_contact_shape;
	// A steady frame allocates next to nothing: the rows' facts per document revision (facts, by row
	// node), the disc layout while the camera, the rows and the path are those it was made for
	// (layout_key), and the badges' places of the layout.
	unsigned facts_revision; bool facts_valid; std::vector<SWorldRowFacts> facts;
	unsigned facts_path_revision;                                                    // the path revision the badges were made for
	bool layout_valid; float layout_key[27]; std::vector<float> badge_x; std::vector<int> badge_line, badge_lines;
	int badge_push_node; float badge_push_dx;      // the selected row whose badges were pushed past its gizmo, and how far (a leader joins them to the disc)
	std::vector<int> layout_row_at; std::vector<float> layout_anchor; std::vector<std::vector<int> > layout_groups; std::vector<std::vector<float> > layout_places;
	// The jump pills per row (SWorldJumpPill), the pills of this frame (row, apex x, y) and the boxes
	// the pill layout keeps clear (scratch, keeps its memory); the level changers' views per changer
	// set (changers_count of them, read at changers_revision).
	std::vector<SWorldJumpPill> jump_pills; std::vector<int> jump_shown; std::vector<float> jump_shown_xy; std::vector<ui::SRect> label_taken;
	std::vector<SWorldChangerView> changers; bool changers_built; size_t changers_count; unsigned changers_revision;
	// The notice marks of the predicted path (spec W6, plan 3 Task 24), found once per path revision
	// (notices_revision) with their texts in code page 1251: the pill's words (the first notice's short
	// name; the full reason for the mark at the first unvouched tick) and the full reason (the hover's
	// tooltip). The marks drawn this frame: their index and their screen point. The horizon's marker
	// with its reason at the path's last tick (spec 12), and the mark at the script's finish when the
	// tail after it is not covered by the verification (review B-18), as drawn this frame (-1: none).
	std::vector<SNoticeMark> notice_marks; std::vector<std::string> notice_pill, notice_tip; bool notices_built; unsigned notices_revision, notices_unvouched;
	std::vector<int> notice_drawn; std::vector<float> notice_xy; std::vector<ui::SRect> notice_taken;   // notice_taken: the pills drawn, which the jump labels keep clear of
	std::string horizon_reason, horizon_pill; int horizon_key_tick, horizon_key_kind; std::string horizon_key_reason;
	int horizon_drawn_tick, tail_drawn_tick; float horizon_xy[2], tail_xy[2];
	// The thrown projectiles (SWorldThrowView per throw; throw_scratch takes each ThrowAt, so that a steady
	// frame copies a flight into memory it already has). Drawn this frame: the throws in view (throw_drawn),
	// the pills placed through the label layout (throw_pills, the throw of each in throw_pill_of), the
	// flying projectile at the playhead (fuse_throw, -1 none; its screen point; fuse_text the fuse left,
	// "1.3 s", empty for a bolt; fuse_left_ms the milliseconds it was made for).
	std::vector<SWorldThrowView> throws; SThrowView throw_scratch;
	std::vector<int> throw_drawn, throw_pill_of; std::vector<float> throw_end_xy; std::vector<ui::SRect> throw_pills;
	int fuse_throw; float fuse_xy[2]; std::string fuse_text; int fuse_left_ms;
};
SWorldState& WorldState();
void ResetWorldState();

// Between TasEdWorldLayer.inl and TasEdGizmo.inl: the handles of the selected gate and the world
// dial. DrawGizmos draws them and records them in WorldState().handles; GizmoPress starts a drag
// when the press is on a handle; GizmoDrag applies the drag of the frame.
void DrawGizmos(SFrameContext& f, const SWorldFrame& frame, CWorldDrawList& out_3d);
// The screen circles (x, y, radius; up to four) that the selected row's gizmo and world dial with its
// value tag cover; the discs of other rows stand outside them. Returns how many there are.
int GizmoKeepOut(SFrameContext& f, const SWorldFrame& frame, float out[12]);
// What the selected row's own badges keep clear of: the gate's handles and the dial's knob as screen
// circles (x, y, radius; up to nine: the move handle also where DrawGizmos last placed it), and the dial's value tag (out_tag; empty when there is none).
// Returns how many circles there are.
int GizmoObstacles(SFrameContext& f, const SWorldFrame& frame, float out[27], ui::SRect& out_tag);
bool GizmoPress(SFrameContext& f, const SWorldFrame& frame, float x, float y);
void GizmoDrag(SFrameContext& f, const SWorldFrame& frame, IWorldQuery& query);

}
