#pragma once

// The editor shell (spec 11, 15, X1, X5, X9, X11, X12): one object that runs a frame of the TAS
// editor. It owns the toolkit's context, the view state, the camera, the rows and the drag payload,
// and wires the key table, the panels and the world layer together: key actions, the camera on the
// real-time clock, the layout, the panels, the world layer, drag and drop between the palette, the
// world, the timeline and the outline, the clipboard of nodes, delete, tooltips and toasts.
// Definitions are in TasEdShell.inl (compiled after every panel's .inl, TasEdStatsPanel.inl with core/TasEdStats.inl, TasEdWorldLayer.inl,
// TasEdGizmo.inl, core/TasEdCamera.inl and core/TasEdKeys.inl).
//
// A frame, in order:
// 0. What is in progress (InProgress): during a drag no key acts but Esc, which ends that drag and
//    nothing else; an armed tile takes Esc first; SShellInput::cancel_drag cancels a drag as Esc does.
//    Every drag ends with its edit group closed and
//    interactive mode off, whatever ends it (the release, Esc, its row gone, its panel hidden, Attach).
// 1. The camera: the mode's pose on the real-time clock (SInput::time), with the fly keys and the
//    look deltas unless a text field had the keys in the frame before; the opening glide (X1).
// 2. The layout of the panels (first person: the top bar and the timeline only).
// 3. The comparison is brought up to date (UpdateComparison), the world layer (before the panels: it
//    reads MouseTaken() of the frame before), then the top bar, outline, timeline, palette,
//    inspector, statistics drawer, the empty-script hint, toasts, the menu.
// 4. Drops and armed clicks on the outline and the timeline (the world, the palette and the
//    inspector place their own), the timeline's seeks, scrubbing and pip drags.
// 5. Key actions. They are decided after the panels ran, because CContext::KeysTaken() is valid
//    only then (a focused field takes the keys); Esc (when nothing was in progress) first leaves a
//    text field, then closes an open menu, and only then opens the menu.
// 6. The actions of the top bar and the menu, loop playback, the selection kept to rows that
//    exist (a node without a row is dropped from it; undo and redo give back the selection of the
//    step they return to, see CShellModel; an outline reorder keeps the moved row selected), tooltips.
//
// Key names are the engine's bind names, as in the key table (kW, kSPACE, mouse2, kESCAPE).

#include <string>
#include <vector>
#include "../core/TasEdKeys.h"
#include "../core/TasEdCamera.h"
#include "TasEdPanels.h"
#include "TasEdWorldLayer.h"

namespace tased {

// cancel_drag: a drag was ended from outside (the game's input lost the buttons): 0 none, 1 a focus
// loss or the console, 2 a reload of the session. The drag in progress is then cancelled whole, as
// Esc cancels it, before any widget sees the release (and with 2 a toast says so).
struct SShellInput { ui::SInput ui; const char* keys_pressed[8]; int keys_pressed_count; const char* keys_held[16]; int keys_held_count; float mouse_dx, mouse_dy; int cancel_drag; };   // key names as in the key table
// hide_body: the real actor is not at the playhead; close_request: -1 none, else IEditorModel::Close
// argument. use_actor_camera: first person (the game's own camera and HUD). hide_hud: every other
// mode (the first-person weapon and HUD are hidden, spec 11.7). hide_overlays: the editor's world
// layer is not drawn this frame (first person). The console key never reaches the shell: the
// receiver opens the console with it (TasEdInput.cpp, G2-M17 of the whole-branch review).
// hide_hud_map: first person with the panels shown: the game's main in-game window (the minimap
// under the top bar, the motion icon, the bars, the weapon and quick-info boxes and the centre
// hints) is not drawn; the weapon and the crosshair stay (spec F9: the game's HUD in full only with
// the panels hidden).
struct SShellOutput { SCameraPose camera; bool use_actor_camera; bool hide_hud; bool hide_body; bool hide_overlays; int close_request; bool hide_hud_map; };
// What is in progress (CEditorShell::InProgress), one at a time: a palette tile dragged, an outline
// row dragged, a timeline scrub, a timer's pip dragged, the work end's flag dragged, a world drag (a
// gate handle, the world dial, an Alt drag), an inspector drag (the dial, a number field, a chip), any
// other widget held, or an armed tile. Esc ends exactly that one: a dragged tile is dropped nowhere,
// an armed tile is disarmed, a value drag cancels its edit group (the document goes back to the group's
// begin, and nothing is left to redo), a scrub ends without a seek. While a drag (anything but an
// armed tile) is in progress no key acts but Esc; the modifiers the drag reads (Ctrl, Alt, Shift of
// SInput) stay.
enum EShellBusy { eShellBusyNone = 0, eShellBusyPaletteTile, eShellBusyOutlineRow, eShellBusyScrub, eShellBusyPip, eShellBusyWorkEnd, eShellBusyWorld, eShellBusyInspector, eShellBusyWidget, eShellBusyArmed };

// The model as the shell uses it and hands it to the panels and the world layer: every call goes on
// to the session's model, and the edit calls also keep the selection of every step of the undo
// history (rows are numbered by node, and node numbers change with edits). The selection of a step is
// stored when the step is made, never by watching frames: an Apply outside a group that changes the
// document stores the selection from before it; a group stores it once, at its first change (an
// Apply that changes the document while the group is open). Undo and redo give back the selection of
// the step they return to (a step without a stored one: nothing selected). While a group is open
// there is no undo or redo (Undo and Redo do nothing, CanUndo and CanRedo say FALSE): the group's
// step is not made yet. CancelGroup puts the document back through the model's CancelGroup (a group
// that changed nothing is only ended), which every model must keep as IEditorModel requires: the
// step and its selection are gone, and the redo history is again what it was before the group.
// Whatever the order of edits, groups, undo and redo, the selection is then the one the user had when
// the revision the document is at was made (the shell reduces it to rows that exist).
class CShellModel : public IEditorModel {
public:
	CShellModel();
	void Attach(IEditorModel* inner, std::vector<int>* selection);   // the session's model and the shell's selection; the history is forgotten
	IEditorModel* Inner() const;
	void Sync();                     // once a frame: forgets stored selections the model's history no longer has (a reload)
	virtual const SDocument& Document() const;
	virtual unsigned DocumentRevision() const;
	virtual bool Apply(const SEdit& edit, std::string* out_error = 0);
	virtual void BeginEditGroup(); virtual void EndEditGroup(); virtual void CancelGroup();
	virtual bool Undo(); virtual bool Redo(); virtual bool CanUndo() const; virtual bool CanRedo() const;
	virtual bool Dirty() const; virtual bool Save(std::string* out_error = 0);
	virtual size_t SampleCount() const; virtual const SSample& Sample(size_t tick) const;
	virtual size_t SimulatedTo() const;
	virtual size_t LiveSampleCount() const; virtual const SSample& LiveSample(size_t tick) const;
	virtual unsigned PathRevision() const;
	virtual void Status(SStatusView& out) const;
	virtual void Info(SInfoView& out) const;
	virtual int TokenTick(int item) const;
	virtual unsigned Playhead() const; virtual bool Playing() const; virtual float PlaySpeed() const;
	virtual void Seek(unsigned tick); virtual void Step(int ticks); virtual void Play(float speed); virtual void Pause();
	virtual void LiveRun(int pace);
	virtual void Verify();
	virtual void ResetByReload();
	virtual bool ActorAtPlayhead() const;
	virtual void SetInteractive(bool on);
	virtual void SetWorkEnd(unsigned tick); virtual unsigned WorkEnd() const;
	virtual size_t LevelChangerCount() const; virtual void LevelChanger(size_t index, SLevelChangerView& out) const;
	virtual bool TakeToast(std::string& out_text, int& out_kind);
	virtual void Close(int how);
	virtual int AmbientStrafebot() const;
	virtual bool CompareLoad(const char* script_key, std::string* out_error);
	virtual void CompareClear();
	virtual size_t CompareSampleCount() const;
	virtual const SSample& CompareSample(size_t tick) const;
	virtual const char* CompareName() const;
	virtual unsigned StartHash() const;
	virtual unsigned CompareStartHash() const;
	virtual int CompareFinishTick() const;
	virtual size_t ProjectCount() const;
	virtual const char* ProjectKey(size_t index) const;
	virtual int SettingCount() const;
	virtual void SettingGet(int index, SSettingView& out) const;
	virtual void SettingSet(int index, int choice);
	virtual bool LiveRunning() const;
	virtual bool SaveVerifying() const;
	virtual void SetPlaySpeed(float speed);
	virtual int FinishTick() const;
	virtual void Advance(int node, unsigned tick);
	virtual unsigned WorldEpochTick() const;
	virtual void SetLivePrediction(bool on);
	virtual bool LivePrediction() const;
	virtual bool OutsideChanged() const;
	virtual bool SaveOver(std::string* out_error = 0);
	virtual int LiveChangerTick() const;
	virtual size_t BotJumpCount() const;
	virtual bool BotJump(size_t index, SBotJumpView& out) const;
	virtual size_t ThrowCount() const;
	virtual bool ThrowAt(size_t i, SThrowView& out) const;
	virtual std::string MovedObjectName(unsigned tick) const;
	virtual bool ChangeQuietly(const SEdit& edit, std::string* out_error = 0);
	virtual bool ChangeQuietlyAsStep(const SEdit& edit, std::string* out_error = 0);
	virtual bool MarkerZonesText(std::string& out_text, std::string& out_path) const;
	virtual bool ExportLookup(const std::string& name, SExportView& out) const;
	virtual bool Export(const std::string& name, bool overwrite, std::string* out_error = 0);
	virtual bool ReplaceScriptText(const std::string& bytes, std::string* out_error = 0);

private:
	void StepMade();                 // the document changed: the step stores the selection from before it
	IEditorModel* m_inner; std::vector<int>* m_selection;
	std::vector<std::vector<int> > m_undo, m_redo;          // the selection of each step of the undo and the redo history
	std::vector<std::vector<int> > m_redo_before_group;     // the redo history when the open group made its step
	int m_depth; unsigned m_group_revision; bool m_group_stored;   // the open group: its depth, the revision at its begin, its step stored
};

class CEditorShell {
public:
	CEditorShell();
	// Starts a session: the follow camera (X1), the panels' and the world layer's state forgotten.
	void Attach(IEditorModel* model, IWorldQuery* query, const SKeyTable* keys);
	void Frame(const SShellInput& in, const ui::SAtlas* atlas, const float actor_position[3], float actor_yaw, float actor_pitch, SShellOutput& out);
	const ui::CDrawList& Draw2D() const; const ui::CDrawList& DrawOverlay() const; const CWorldDrawList& Draw3D() const;
	// The matrices of this frame, for the renderer. Draw3D() is scissored to its world_rect: the
	// editor's 3D marks do not show through the panels' glass (the game world does).
	void WorldFrame(SWorldFrame& out) const;
	SViewState& View();
	// Additions for the renderer, the tests and the preview tool: the context (its draw lists'
	// logs), the panels' rectangles of the last frame, the camera, the rows of the last frame.
	ui::CContext& Context();
	const SPanelRects& Rects() const;
	CEditorCamera& Camera();
	const std::vector<SNodeView>& Rows() const;
	EShellBusy InProgress() const;                  // what is in progress now (EShellBusy)
	// The menu asks before leaving with unsaved edits: 0 not asking, 1 "Exit without saving" asks
	// (Discard and exit, Cancel), 2 "Main menu" asks (Save and leave, Discard and leave, Cancel).
	int LeaveConfirm() const;
	// "Save and exit to browser" and "Save and leave" wait for the save's verification (verify on save):
	// -1 not waiting, else the Close argument the session leaves with once the verdict is stored.
	int LeaveWaiting() const;
	bool ScriptTextOpen() const;   // the script text window (the outline's caption button) is open
	int ExportStep() const;   // the export dialog (the menu's "Export script"): 0 closed, 1 the name, 2 the question before writing over a file
	// The opening glide (X1) starts again from the next frame, from the actor's eyes: the game's glue
	// calls it when the session's first run has ended, so that the glide is not spent during that run.
	void StartIntro();
	// The level ray of the world layer (Attach's query); NULL: the world layer is not built (the game's
	// glue while a boot loads the level).
	void SetWorldQuery(IWorldQuery* query);
	// The point the follow camera framed in the last frame, before the panels' off-centre shift: the
	// predicted sample ahead of the playhead (the actor's own position while there is no path).
	void FollowTarget(float out[3]) const;
	// Camera bookmarks (spec 11.7, plan 3 Task 24): "camera_<slot> = x,y,z,yaw_deg,pitch_deg" in the
	// script's [editor] section, slot 1 to 4. SaveBookmark stores the shell's camera pose as a quiet
	// edit of the document (IEditorModel::ChangeQuietly); LoadBookmark puts the shell's camera there in
	// free mode. out_text: the stored value; FALSE with the reason (no such bookmark, a read-only
	// script, a slot out of range). The keys (camera_bookmark_<n>, save_camera_bookmark_<n>) and the
	// console command tas_editor_cam_bookmark (while the editor owns the view) use them.
	bool SaveBookmark(int slot, std::string& out_text, std::string& out_error);
	bool LoadBookmark(int slot, std::string& out_text, std::string& out_error);

private:
	void KeyActions(SFrameContext& f, const SShellInput& in, bool menu_was_open);
	void DoAction(SFrameContext& f, int action);
	void DoTopBar(SFrameContext& f, ETopBarAction action);
	void DoMenu(SFrameContext& f, EMenuAction action);
	void LeaveConfirmPopup(SFrameContext& f);               // the confirm step of LeaveConfirm(): a panel in the middle of the screen over a shade
	void SaveAndLeave(SFrameContext& f, int how);            // the save key's save, then leave (at once, or after the save's verification)
	void LeaveWaitPopup(SFrameContext& f);                   // "Verifying the saved script..." with "Leave now", in the menu's place
	void ScriptTextPopup(SFrameContext& f);                  // the script text window: a notepad-like modal over a shade, the raw text of the script with Discard and Save
	void OpenScriptText();                                   // fills the window's buffer from the document and opens it (ScriptTextPopup, from the next frame on)
	void ExportPopup(SFrameContext& f);                      // the export dialog: the name step, then the question before writing over a file; a panel in the middle of the screen over a shade
	void Timeline(SFrameContext& f, const STimelineResult& t);
	void Drops(SFrameContext& f, int outline_clicked);
	void SelectRow(SFrameContext& f, int node, bool seek);
	void PlaceAtTick(SFrameContext& f, int element, int tick);
	void PlaceOnNode(SFrameContext& f, int element, int node);
	void DeleteSelection(SFrameContext& f);
	void ClearScript(SFrameContext& f);
	// A copied row is what the user put into it (SRowCopy, core/TasEdDocument.h).
	void CopySelection(SFrameContext& f, std::vector<SRowCopy>& out);
	void Paste(SFrameContext& f, const std::vector<SRowCopy>& clip);
	void NudgeYaw(SFrameContext& f, float degrees);
	void NudgeTimer(SFrameContext& f, int ticks);
	void ToggleStrafebot(SFrameContext& f);
	void PlayFrom(unsigned tick, float speed = -1);                 // speed -1: the model's play speed
	void FocusSelection();
	int  SelectedRowIndex() const;
	int  RowIndexOf(int node) const;
	void LoopPlayback();
	void KeepSelection();
	// What is in progress: Esc's cancel, and the value groups closed whatever ends a drag.
	void CancelInProgress(EShellBusy what);
	void CancelEveryDrag(EShellBusy first);          // Esc: gives back every open drag, whichever kind is named first
	void RevertGroup();                                      // cancels the open value group (CShellModel::CancelGroup)
	void CloseGroups(bool inspector_ran, bool world_ran);    // closes a group whose panel did not run this frame
	void EndAllDrags();                                      // the session closes: every open group is closed
	void UndoRedo(bool undo);                                // the selection comes back with the step (CShellModel)
	void ReorderSelection(const std::vector<int>& old_nodes, int from_index, int to_index);

	CShellModel m_history;                                   // the session's model, with the selection of every history step
	IEditorModel* m_model; IWorldQuery* m_query; const SKeyTable* m_keys;   // m_model is &m_history while a model is attached
	ui::CContext m_ctx;
	SViewState m_view;
	std::vector<SNodeView> m_rows;
	CEditorCamera m_camera;
	CWorldDrawList m_3d;
	SWorldFrame m_frame;
	SPanelRects m_rects;
	SDragPayload m_drag;
	bool m_started; double m_last_time; bool m_keys_taken_last; bool m_looking; bool m_left_cancelled; bool m_masked[3];
	float m_actor[3]; float m_actor_yaw, m_actor_pitch;
	// The follow camera's look-ahead (the trail ahead of the playhead) of the last frame whose samples
	// held it: kept while a re-simulation has not made those samples again, so that the camera, and
	// with it every pointer ray of a world drag, does not shift while the run catches up.
	SVec m_follow_offset; bool m_follow_kept;
	int m_hover_tick;                                         // the tick under the pointer this frame, in the world or on the timeline; -1 none
	int m_hover_place_tick;                                   // the same tick for placing: on the timeline not clamped to the path; -1 none
	float m_follow_target[3];                                 // FollowTarget()
	// The timeline's pip drag: an edit group with interactive mode, the wait item and its value at the press.
	bool m_pip_group; int m_pip_item; float m_pip_base, m_pip_last;
	bool m_scrubbing; unsigned m_scrub_tick;
	std::vector<SRowCopy> m_clip;                              // the clipboard of rows
	int m_pip_node;                                            // the dragged pip's node: the drag ends when its wait item changes
	bool m_flag_drag; unsigned m_flag_base;                    // the work end's flag is dragged; the work end at its press
	int m_menu_tick;                                           // the hovered tick when the menu opened, -1 none
	bool m_was_playing;                                        // the model played at the end of the last frame (the loop wraps at the path's end)
	int m_close_request;
	int m_leave_confirm;                                       // LeaveConfirm()
	bool m_reload_toast;                                       // a reload cancelled a drag: the toast says so in this frame
	bool m_tile_dropped;                                       // a dragged tile was let go in the last frame: its drag is over (a reload for its drop cancels nothing)
	int m_leave_wait;                                          // LeaveWaiting()
	bool m_st_open;                                            // ScriptTextOpen()
	ui::STextArea m_st_area;                                   // the window's text (Windows-1251, '\n' line ends) and its editing state
	std::string m_st_original;                                 // the text as it was opened: Save and Esc compare with it
	std::string m_st_eol;                                      // the line end the text goes back with: "\r\n" when the opened bytes held one, else "\n"
	std::string m_st_note;                                     // the note at the bar's left (Windows-1251): why the text is read-only; empty shows Ln and Col
	std::string m_st_failure;                                  // the bar's red text: why the last Save was refused, or the Esc hint (Windows-1251), until the text changes
	bool m_st_failed, m_st_read_only, m_st_focus;              // m_st_failure is a refusal (the bar says "Not applied: "); the text cannot be changed; the text area takes the focus on its next draw
	int m_export_step;                                         // ExportStep()
	std::string m_export_name;                                 // the name field's committed text (Windows-1251)
	bool m_export_focus;                                       // the name field takes the focus on its next draw
	std::string m_export_checked;                              // the name (Windows-1251) m_export_view was looked up for
	std::string m_export_failure;                              // why the last export failed (UTF-8); the status line shows it until the name changes
	float m_export_w;                                          // the widest the name step's panel was in this opening (it does not shrink while typing)
	SExportView m_export_view; bool m_export_valid;            // the lookup of m_export_checked, and whether the name was accepted
	unsigned m_loop_revision;                                  // the document revision loop playback saw last (an edit restarts the loop)
	bool m_loop_resume;                                        // an edit stopped the loop: its stretch is asked for again once the row has its tick
	bool m_press_shift;                                        // Shift was held at the press of the left button (it counts for the click's release too)
	bool m_click_shift;                                        // m_press_shift on a frame that can judge the click (its release, or the frame after a one-frame click)
	bool m_press_released;                                     // the left button was pressed and released in the last frame
};

}
