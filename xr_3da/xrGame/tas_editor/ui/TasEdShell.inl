// Definitions of ui/TasEdShell.h. Compiled once per program, after the panels' .inl files,
// TasEdWorldLayer.inl, TasEdGizmo.inl, core/TasEdCamera.inl and core/TasEdKeys.inl.
#include <climits>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include "TasEdShell.h"

namespace tased {

namespace shell_detail {

inline SVec V3(const float p[3]) { SVec v = { p[0], p[1], p[2] }; return v; }

// The status line of the export dialog's name step in Windows-1251 with its colour: the failure of the
// last export, else what the looked-up name stands for (refused, a file that exists, a new file).
inline void ExportStatus(bool valid, const SExportView& view, const std::string& failure, std::string& out_text, ui::Color& out_tone)
{
	out_tone = ui::kTextDim;
	if (!failure.empty()) { Utf8ToCp1251("Cannot export: " + failure, out_text); out_tone = ui::kError; }
	else if (!valid) { Utf8ToCp1251(view.error, out_text); out_tone = ui::kError; }
	else if (view.exists) { Utf8ToCp1251(view.file + " exists already: exporting will overwrite its contents", out_text); out_tone = ui::kWarning; }
	else Utf8ToCp1251("A new file: " + view.file, out_text);
}

}   // namespace shell_detail

// ---------------------------------------------------------------------------------------------
// The model with the selection of every history step
// ---------------------------------------------------------------------------------------------
CShellModel::CShellModel() : m_inner(0), m_selection(0), m_depth(0), m_group_revision(0), m_group_stored(false) {}

void CShellModel::Attach(IEditorModel* inner, std::vector<int>* selection)
{
	m_inner = inner; m_selection = selection;
	m_undo.clear(); m_redo.clear(); m_redo_before_group.clear();
	m_depth = 0; m_group_revision = 0; m_group_stored = false;
}

IEditorModel* CShellModel::Inner() const { return m_inner; }

void CShellModel::Sync()
{
	if (!m_inner->CanUndo()) m_undo.clear();
	if (!m_inner->CanRedo()) m_redo.clear();
}

void CShellModel::StepMade()
{
	if (m_depth > 0)
	{
		if (m_group_stored) return;                          // a group is one step, stored at its first change
		m_group_stored = true;
		m_redo_before_group.swap(m_redo);                    // back if the group is cancelled
	}
	m_redo.clear();
	m_undo.push_back(*m_selection);
	if (m_undo.size() > (size_t)ui::kShellSelectionHistory) m_undo.erase(m_undo.begin());
}

bool CShellModel::Apply(const SEdit& edit, std::string* out_error)
{
	const unsigned before = m_inner->DocumentRevision();
	const bool ok = m_inner->Apply(edit, out_error);
	if (m_inner->DocumentRevision() != before) StepMade();
	return ok;
}

void CShellModel::BeginEditGroup()
{
	if (m_depth++ == 0) { m_group_revision = m_inner->DocumentRevision(); m_group_stored = false; m_redo_before_group.clear(); }
	m_inner->BeginEditGroup();
}

void CShellModel::EndEditGroup()
{
	m_inner->EndEditGroup();
	if (m_depth > 0 && --m_depth == 0) { m_group_stored = false; m_redo_before_group.clear(); }
}

void CShellModel::CancelGroup()
{
	if (m_depth == 0) return;
	const bool changed = m_inner->DocumentRevision() != m_group_revision;
	m_depth = 0;
	if (changed) m_inner->CancelGroup(); else m_inner->EndEditGroup();
	if (m_group_stored)
	{
		if (!m_undo.empty()) { *m_selection = m_undo.back(); m_undo.pop_back(); }
		m_redo.swap(m_redo_before_group);
	}
	m_group_stored = false; m_redo_before_group.clear();
}

bool CShellModel::Undo()
{
	if (m_depth > 0 || !m_inner->Undo()) return false;      // no undo while a group is open: its step is not made yet
	m_redo.push_back(*m_selection);
	if (m_undo.empty()) m_selection->clear();                // no selection stored for that step
	else { *m_selection = m_undo.back(); m_undo.pop_back(); }
	return true;
}

bool CShellModel::Redo()
{
	if (m_depth > 0 || !m_inner->Redo()) return false;      // nor redo
	m_undo.push_back(*m_selection);
	if (m_redo.empty()) m_selection->clear();
	else { *m_selection = m_redo.back(); m_redo.pop_back(); }
	return true;
}

const SDocument& CShellModel::Document() const { return m_inner->Document(); }
unsigned CShellModel::DocumentRevision() const { return m_inner->DocumentRevision(); }
bool CShellModel::CanUndo() const { return m_depth == 0 && m_inner->CanUndo(); }
bool CShellModel::CanRedo() const { return m_depth == 0 && m_inner->CanRedo(); }
bool CShellModel::Dirty() const { return m_inner->Dirty(); }
bool CShellModel::Save(std::string* out_error) { return m_inner->Save(out_error); }
bool CShellModel::OutsideChanged() const { return m_inner->OutsideChanged(); }
bool CShellModel::SaveOver(std::string* out_error) { return m_inner->SaveOver(out_error); }
size_t CShellModel::SampleCount() const { return m_inner->SampleCount(); }
const SSample& CShellModel::Sample(size_t tick) const { return m_inner->Sample(tick); }
size_t CShellModel::SimulatedTo() const { return m_inner->SimulatedTo(); }
size_t CShellModel::LiveSampleCount() const { return m_inner->LiveSampleCount(); }
const SSample& CShellModel::LiveSample(size_t tick) const { return m_inner->LiveSample(tick); }
unsigned CShellModel::PathRevision() const { return m_inner->PathRevision(); }
void CShellModel::Status(SStatusView& out) const { m_inner->Status(out); }
void CShellModel::Info(SInfoView& out) const { m_inner->Info(out); }
int CShellModel::TokenTick(int item) const { return m_inner->TokenTick(item); }
unsigned CShellModel::Playhead() const { return m_inner->Playhead(); }
bool CShellModel::Playing() const { return m_inner->Playing(); }
float CShellModel::PlaySpeed() const { return m_inner->PlaySpeed(); }
void CShellModel::Seek(unsigned tick) { m_inner->Seek(tick); }
void CShellModel::Step(int ticks) { m_inner->Step(ticks); }
void CShellModel::Play(float speed) { m_inner->Play(speed); }
void CShellModel::Pause() { m_inner->Pause(); }
void CShellModel::LiveRun(int pace) { m_inner->LiveRun(pace); }
void CShellModel::Verify() { m_inner->Verify(); }
void CShellModel::ResetByReload() { m_inner->ResetByReload(); }
bool CShellModel::ActorAtPlayhead() const { return m_inner->ActorAtPlayhead(); }
void CShellModel::SetInteractive(bool on) { m_inner->SetInteractive(on); }
void CShellModel::SetWorkEnd(unsigned tick) { m_inner->SetWorkEnd(tick); }
unsigned CShellModel::WorkEnd() const { return m_inner->WorkEnd(); }
size_t CShellModel::LevelChangerCount() const { return m_inner->LevelChangerCount(); }
void CShellModel::LevelChanger(size_t index, SLevelChangerView& out) const { m_inner->LevelChanger(index, out); }
bool CShellModel::TakeToast(std::string& out_text, int& out_kind) { return m_inner->TakeToast(out_text, out_kind); }
void CShellModel::Close(int how) { m_inner->Close(how); }
int CShellModel::AmbientStrafebot() const { return m_inner->AmbientStrafebot(); }
bool CShellModel::CompareLoad(const char* script_key, std::string* out_error) { return m_inner->CompareLoad(script_key, out_error); }
void CShellModel::CompareClear() { m_inner->CompareClear(); }
size_t CShellModel::CompareSampleCount() const { return m_inner->CompareSampleCount(); }
const SSample& CShellModel::CompareSample(size_t tick) const { return m_inner->CompareSample(tick); }
const char* CShellModel::CompareName() const { return m_inner->CompareName(); }
unsigned CShellModel::StartHash() const { return m_inner->StartHash(); }
unsigned CShellModel::CompareStartHash() const { return m_inner->CompareStartHash(); }
int CShellModel::CompareFinishTick() const { return m_inner->CompareFinishTick(); }
size_t CShellModel::ProjectCount() const { return m_inner->ProjectCount(); }
const char* CShellModel::ProjectKey(size_t index) const { return m_inner->ProjectKey(index); }
int CShellModel::SettingCount() const { return m_inner->SettingCount(); }
void CShellModel::SettingGet(int index, SSettingView& out) const { m_inner->SettingGet(index, out); }
void CShellModel::SettingSet(int index, int choice) { m_inner->SettingSet(index, choice); }
bool CShellModel::LiveRunning() const { return m_inner->LiveRunning(); }
bool CShellModel::SaveVerifying() const { return m_inner->SaveVerifying(); }
void CShellModel::SetPlaySpeed(float speed) { m_inner->SetPlaySpeed(speed); }
int CShellModel::FinishTick() const { return m_inner->FinishTick(); }
void CShellModel::Advance(int node, unsigned tick) { m_inner->Advance(node, tick); }
unsigned CShellModel::WorldEpochTick() const { return m_inner->WorldEpochTick(); }
void CShellModel::SetLivePrediction(bool on) { m_inner->SetLivePrediction(on); }
bool CShellModel::LivePrediction() const { return m_inner->LivePrediction(); }
int CShellModel::LiveChangerTick() const { return m_inner->LiveChangerTick(); }
size_t CShellModel::BotJumpCount() const { return m_inner->BotJumpCount(); }
bool CShellModel::BotJump(size_t index, SBotJumpView& out) const { return m_inner->BotJump(index, out); }
size_t CShellModel::ThrowCount() const { return m_inner->ThrowCount(); }
bool CShellModel::ThrowAt(size_t i, SThrowView& out) const { return m_inner->ThrowAt(i, out); }
std::string CShellModel::MovedObjectName(unsigned tick) const { return m_inner->MovedObjectName(tick); }
bool CShellModel::ChangeQuietly(const SEdit& edit, std::string* out_error) { return m_inner->ChangeQuietly(edit, out_error); }
bool CShellModel::ChangeQuietlyAsStep(const SEdit& edit, std::string* out_error)
{
	const std::string before = WriteScript(m_inner->Document());
	const bool ok = m_inner->ChangeQuietlyAsStep(edit, out_error);
	if (ok && m_depth == 0 && WriteScript(m_inner->Document()) != before) StepMade();      // a step of its own: the selection of this moment goes with it
	return ok;
}
bool CShellModel::MarkerZonesText(std::string& out_text, std::string& out_path) const { return m_inner->MarkerZonesText(out_text, out_path); }
bool CShellModel::ExportLookup(const std::string& name, SExportView& out) const { return m_inner->ExportLookup(name, out); }
bool CShellModel::Export(const std::string& name, bool overwrite, std::string* out_error) { return m_inner->Export(name, overwrite, out_error); }
bool CShellModel::ReplaceScriptText(const std::string& bytes, std::string* out_error)
{
	const unsigned before = m_inner->DocumentRevision();
	const bool ok = m_inner->ReplaceScriptText(bytes, out_error);
	if (m_inner->DocumentRevision() != before) StepMade();
	return ok;
}

// ---------------------------------------------------------------------------------------------
// The shell
// ---------------------------------------------------------------------------------------------
CEditorShell::CEditorShell()
	: m_model(0), m_query(0), m_keys(0), m_started(false), m_last_time(0), m_keys_taken_last(false), m_looking(false), m_left_cancelled(false),
	  m_actor_yaw(0), m_actor_pitch(0), m_follow_kept(false), m_hover_tick(-1), m_hover_place_tick(-1), m_pip_group(false), m_pip_item(-1), m_pip_base(0), m_pip_last(0),
	  m_scrubbing(false), m_scrub_tick(0), m_close_request(-1), m_pip_node(-1),
	  m_flag_drag(false), m_flag_base(0), m_menu_tick(-1), m_was_playing(false), m_leave_confirm(0), m_reload_toast(false), m_tile_dropped(false), m_leave_wait(-1), m_export_step(0), m_st_open(false), m_st_failed(false), m_st_read_only(false), m_st_focus(false), m_export_focus(false), m_export_w(0), m_export_valid(false), m_loop_revision(0), m_loop_resume(false), m_press_shift(false), m_click_shift(false), m_press_released(false)
{
	m_masked[0] = m_masked[1] = m_masked[2] = false;
	DefaultViewState(m_view);
	m_view.camera = eCameraFollow;
	memset(&m_frame, 0, sizeof(m_frame));
	memset(&m_rects, 0, sizeof(m_rects));
	memset(&m_drag, 0, sizeof(m_drag));
	m_drag.element_id = -1;
	m_actor[0] = m_actor[1] = m_actor[2] = 0;
	m_follow_offset.x = m_follow_offset.y = m_follow_offset.z = 0;
	m_follow_target[0] = m_follow_target[1] = m_follow_target[2] = 0;
}

void CEditorShell::Attach(IEditorModel* model, IWorldQuery* query, const SKeyTable* keys)
{
	if (m_model) EndAllDrags();                             // the session that closes leaves no group open
	DefaultViewState(m_view);
	m_history.Attach(model, &m_view.selected_nodes);
	m_model = model ? &m_history : 0; m_query = query; m_keys = keys;
	ResetPanelState(); ResetWorldState();
	m_ctx.ClearFocus(); m_ctx.Toolkit().scroll_y.clear();     // no focus and no scroll offset of the last session
	m_view.camera = eCameraFollow;                         // spec X1: the default view is the follow camera
	m_rows.clear();
	m_started = false; m_looking = false; m_keys_taken_last = false; m_follow_kept = false; m_left_cancelled = false; m_masked[0] = m_masked[1] = m_masked[2] = false;
	m_hover_tick = -1; m_hover_place_tick = -1; m_pip_group = false; m_pip_item = -1; m_pip_node = -1; m_scrubbing = false;
	m_flag_drag = false; m_menu_tick = -1; m_was_playing = false; m_leave_confirm = 0; m_reload_toast = false; m_tile_dropped = false; m_leave_wait = -1; m_export_step = 0; m_st_open = false; m_st_area = ui::STextArea(); m_st_original.clear(); m_st_eol.clear(); m_st_note.clear(); m_st_failure.clear(); m_st_failed = m_st_read_only = m_st_focus = false; m_export_focus = false; m_export_valid = false; m_export_name.clear(); m_export_checked.clear(); m_export_failure.clear(); m_export_w = 0; m_export_view = SExportView(); m_loop_revision = model ? model->DocumentRevision() : 0; m_loop_resume = false;
	memset(&m_drag, 0, sizeof(m_drag));
	m_drag.element_id = -1;
	m_clip.clear();
	m_3d.Clear();
}

const ui::CDrawList& CEditorShell::Draw2D() const { return const_cast<ui::CContext&>(m_ctx).Draw(); }
const ui::CDrawList& CEditorShell::DrawOverlay() const { return const_cast<ui::CContext&>(m_ctx).Overlay(); }
const CWorldDrawList& CEditorShell::Draw3D() const { return m_3d; }
void CEditorShell::WorldFrame(SWorldFrame& out) const { out = m_frame; }
SViewState& CEditorShell::View() { return m_view; }
ui::CContext& CEditorShell::Context() { return m_ctx; }
const SPanelRects& CEditorShell::Rects() const { return m_rects; }
CEditorCamera& CEditorShell::Camera() { return m_camera; }
const std::vector<SNodeView>& CEditorShell::Rows() const { return m_rows; }
void CEditorShell::FollowTarget(float out[3]) const { for (int k = 0; k < 3; ++k) out[k] = m_follow_target[k]; }

EShellBusy CEditorShell::InProgress() const
{
	const SPanelState& ps = PanelState();
	const SWorldState& ws = WorldState();
	if (m_drag.active) return eShellBusyPaletteTile;
	if (ps.drag_active && ps.drag_moved && !ps.drag_cancelled) return eShellBusyOutlineRow;
	if (ps.tl_scrub) return eShellBusyScrub;
	if (m_pip_group || (ps.tl_pip_down && ps.tl_pip_moved)) return eShellBusyPip;
	if (ps.tl_flag_down) return eShellBusyWorkEnd;
	if (ws.group_open || (ws.drag != eWorldDragNone && ws.drag != eWorldDragClick)) return eShellBusyWorld;
	if (ps.ins_group_open || (ps.ins_chip_down && ps.ins_chip_moved)) return eShellBusyInspector;
	if (m_ctx.AnyActive()) return eShellBusyWidget;
	if (m_view.armed_element >= 0) return eShellBusyArmed;
	return eShellBusyNone;
}

void CEditorShell::Frame(const SShellInput& in_raw, const ui::SAtlas* atlas, const float actor_position[3], float actor_yaw, float actor_pitch, SShellOutput& out)
{
	using namespace ui;
	using namespace shell_detail;
	memset(&out, 0, sizeof(out));
	out.close_request = -1;
	m_close_request = -1;
	if (!m_model) return;
	IEditorModel& m = *m_model;
	m_history.Sync();
	// The grid and angle steps of snapping are the model's settings (spec 11.4): one source.
	for (int i = 0, count = m.SettingCount(); i < count; ++i)
	{
		SSettingView s; m.SettingGet(i, s);
		if (s.current < 0 || s.current >= (int)s.choices.size()) continue;
		const float value = (float)atof(s.choices[s.current].c_str());
		if (value <= 0) continue;
		if (s.id == "grid_step") m_view.grid_step = value;
		else if (s.id == "angle_step") m_view.angle_step = value;
	}
	// 0. What is in progress. During a drag no key acts but Esc, which ends exactly that drag; an armed
	// tile takes Esc before anything else. Only when nothing is in progress does Esc go on to its other
	// meanings (a text field, the menu).
	SShellInput in = in_raw;
	// A Shift held at the press of a click counts for its release too, where a click on a row acts or
	// keeps a tile armed (the play test's P27: Shift and the button let go in either order). The frame's
	// Shift stays what the keyboard says: only the code that judges a click reads m_press_shift, so a
	// drag begun with Shift and finished without it does not snap on its release. m_click_shift is that
	// Shift on the frame a click can be judged: the frame of the release, or the frame after a press
	// and its release in one frame (the kit reports such a click one frame late).
	const bool late_click = m_press_released;
	if (in.ui.pressed[0]) m_press_shift = in.ui.shift;
	m_click_shift = m_press_shift && (in.ui.released[0] || late_click);
	m_press_released = in.ui.pressed[0] && in.ui.released[0];
	if (!in.ui.down[0] && !in.ui.released[0] && !in.ui.pressed[0]) m_press_shift = false;
	in.ui.scale = DrawScale(kReferenceHeight, in.ui.scale > 0 ? in.ui.scale : 1.f);    // the caller's draw scale (DrawScale of its screen and interface scale), held to the same range
	// A tile let go in the last frame is over before anything of this frame runs (the palette ends its
	// drag the frame after the drop): a reload that re-runs its drop does not cancel it.
	if (m_tile_dropped) { m_drag.active = false; m_tile_dropped = false; }
	// While the left button holds a drag of a value, or holds a press that Esc ended, a press of another
	// button starts nothing (no pan, no look, no second busy kind): the press and its hold are taken out
	// of the frame until that button is up again.
	if (!in.ui.down[0] && !in.ui.pressed[0]) m_left_cancelled = false;
	{
		const EShellBusy was = InProgress();
		const bool left_holds = (in.ui.down[0] || in.ui.pressed[0]) && !in.ui.released[0] && ((was != eShellBusyNone && was != eShellBusyArmed) || m_left_cancelled);
		for (int b = 1; b < 3; ++b)
		{
			const bool pressed_now = in.ui.pressed[b], up = !in.ui.down[b] && !pressed_now;
			if (left_holds && pressed_now) m_masked[b] = true;
			else if (up) { m_masked[b] = false; continue; }
			if (m_masked[b]) { in.ui.pressed[b] = false; in.ui.down[b] = false; in.ui.released[b] = false; }
		}
	}
	{
		const EShellBusy busy = InProgress();
		bool esc = false;
		for (int i = 0; i < in.keys_pressed_count && i < 8; ++i) if (in.keys_pressed[i] && !strcmp(in.keys_pressed[i], "kESCAPE")) esc = true;
		if (busy != eShellBusyNone && busy != eShellBusyArmed)
		{
			in.keys_pressed_count = 0; in.keys_held_count = 0; in.ui.key_count = 0; in.ui.text[0] = 0;
			// A drag ended from outside (a reload, a focus loss, the console) is cancelled whole, as Esc
			// cancels it: no widget of this frame sees the release that came with it.
			if (in.cancel_drag)
			{
				for (int b = 0; b < 3; ++b) { in.ui.down[b] = false; in.ui.pressed[b] = false; in.ui.released[b] = false; }
				if (in.cancel_drag == 2) m_reload_toast = true;
				esc = true;
			}
			if (esc) { CancelEveryDrag(busy); m_left_cancelled = in.ui.down[0] || in.ui.pressed[0]; }
		}
		else if (busy == eShellBusyArmed && esc)
		{
			CancelInProgress(busy);
			int n = 0;
			for (int i = 0; i < in.keys_pressed_count && i < 8; ++i) if (!in.keys_pressed[i] || strcmp(in.keys_pressed[i], "kESCAPE")) in.keys_pressed[n++] = in.keys_pressed[i];
			in.keys_pressed_count = n;
			n = 0;
			for (int i = 0; i < in.ui.key_count && i < 8; ++i) if (in.ui.keys[i] != ui::eKeyEscape) in.ui.keys[n++] = in.ui.keys[i];
			in.ui.key_count = n;
		}
	}
	m_tile_dropped = m_drag.active && in.ui.released[0];
	for (int k = 0; k < 3; ++k) m_actor[k] = actor_position[k];
	m_actor_yaw = actor_yaw; m_actor_pitch = actor_pitch;
	const SInput& ui_in = in.ui;
	const float sw = ui_in.screen_w, sh = ui_in.screen_h, scale = ui_in.scale;
	const bool first_person = m_view.camera == eCameraFirstPerson;
	if (first_person && m_view.armed_element >= 0) { m_view.armed_element = -1; m_view.armed_sticky = false; }    // nothing can be placed there
	const SVec actor = V3(actor_position);

	// 1. The camera, on the real-time clock. Follow aims at the trail ahead of the playhead: at the
	// predicted samples, not at the game's actor, so that its target is a function of the path and
	// the playhead alone, at every tick of the path, its last one included. During a live run it
	// therefore follows the prediction, not a live actor that diverges from it (a live run forces
	// first person; the model tells the shell nothing of a live run's state).
	SVec follow = actor; float heading = actor_yaw;
	{
		const size_t count = m.SampleCount();
		// While a re-simulation has not made the samples up to the look-ahead again, the offset of the
		// last frame that had them stands (the path's own end cuts it only once the run is over).
		SStatusView status; m.Status(status);
		const bool catching_up = status.status == eStatusSimulating && m_follow_kept;
		if (count)
		{
			SInfoView info; m.Info(info);
			const size_t ph = m.Playhead() < count ? m.Playhead() : count - 1;
			const size_t want = m.Playhead() + (size_t)(kShellFollowAheadSeconds / (info.tick_seconds > 0 ? info.tick_seconds : 0.01f) + 0.5f);
			size_t ahead = want;
			if (ahead >= count) ahead = count - 1;
			SVec offset = Sub(V3(m.Sample(ahead).pos), V3(m.Sample(ph).pos));
			const bool held = want >= count && catching_up;
			if (held) offset = m_follow_offset;
			else { m_follow_offset = offset; m_follow_kept = true; }
			// The predicted sample ahead; while a re-simulation has not made it again, the playhead's pose
			// (the sample the glue hands the shell) plus the held look-ahead, so that the camera does not
			// shift while the run catches up.
			follow = held ? Add(actor, offset) : V3(m.Sample(ahead).pos);
			if (offset.x * offset.x + offset.z * offset.z > kShellFollowMinTravelM * kShellFollowMinTravelM) heading = atan2f(offset.x, offset.z);
		}
		else if (catching_up)
		{
			follow = Add(actor, m_follow_offset);
			if (m_follow_offset.x * m_follow_offset.x + m_follow_offset.z * m_follow_offset.z > kShellFollowMinTravelM * kShellFollowMinTravelM) heading = atan2f(m_follow_offset.x, m_follow_offset.z);
		}
		m_follow_target[0] = follow.x; m_follow_target[1] = follow.y; m_follow_target[2] = follow.z;
		// The camera looks at the middle of the screen, the panels leave the world off-centre: the point
		// it orbits moves so that the trail ahead stands in the middle of the world's rectangle (last
		// frame's camera and rectangle).
		if (m_started && Width(m_rects.world) > 0 && Height(m_rects.world) > 0 && sw > 0 && sh > 0)
		{
			SVec dir, up, right;
			m_camera.Vectors(dir, up, right);
			const float aspect = sw / sh, kDeg = 3.14159265f / 180.f;
			const float half_v = tanf(VerticalFovDeg(m_camera.Pose().fov_deg, aspect) * kDeg * 0.5f), half_h = half_v * aspect;
			const float distance = Length(Sub(m_camera.Pose().position, follow));
			const float dx = ((m_rects.world.x0 + m_rects.world.x1) * 0.5f - sw * 0.5f) / (sw * 0.5f), dy = (sh * 0.5f - (m_rects.world.y0 + m_rects.world.y1) * 0.5f) / (sh * 0.5f);
			follow = Sub(follow, Add(Scale(right, dx * half_h * distance), Scale(up, dy * half_v * distance)));
		}
	}
	float dt = 0;
	if (!m_started)
	{
		m_started = true;
		const float kDeg = 3.14159265f / 180.f;
		m_camera.Reset(follow, heading);
		m_camera.SetOrbit(heading + kShellFollowSideDeg * kDeg, kShellFollowPitchDeg * kDeg, kShellFollowDistanceM);
		SCameraPose eyes; eyes.position = actor; eyes.yaw = actor_yaw; eyes.pitch = actor_pitch; eyes.fov_deg = camera_detail::kDefaultFov;
		m_camera.SetPose(eyes);
		m_camera.GlideFrom(eyes, kShellIntroSeconds);
		m_view.intro_time = 0;
	}
	else
	{
		dt = (float)(ui_in.time - m_last_time);
		if (!(dt > 0)) dt = 0;
		if (dt > kShellMaxFrameSeconds) dt = kShellMaxFrameSeconds;
		m_view.intro_time += dt;
	}
	m_last_time = ui_in.time;
	{
		SCameraInput ci; memset(&ci, 0, sizeof(ci));
		ci.dt = dt;
		bool look_held = false;
		if (m_keys)
			for (int i = 0; i < in.keys_held_count && i < 16; ++i)
			{
				if (!in.keys_held[i]) continue;
				const int a = ActionForKey(*m_keys, in.keys_held[i], ui_in.ctrl);
				if (a == eActLook) look_held = true;
				if (m_keys_taken_last) continue;           // a text field had the keys
				switch (a)
				{
				case eActFlyForward: ci.forward += 1; break;
				case eActFlyBack: ci.forward -= 1; break;
				case eActFlyRight: ci.right += 1; break;
				case eActFlyLeft: ci.right -= 1; break;
				case eActFlyUp: ci.up += 1; break;
				case eActFlyDown: ci.up -= 1; break;
				case eActFlyFast: ci.fast = true; break;
				default: break;
				}
			}
		const bool over_world = ui_in.mouse_valid && Contains(m_rects.world, ui_in.mouse_x, ui_in.mouse_y) && !m_ctx.PointerOverPanel();
		if (!look_held) m_looking = false;
		else if (over_world) m_looking = true;
		if (m_looking) { ci.look_dx = in.mouse_dx; ci.look_dy = in.mouse_dy; }
		if (over_world && !ui_in.alt && !m_ctx.MouseTaken()) ci.wheel = ui_in.wheel;
		m_camera.SetAspect(sh > 0 ? sw / sh : camera_detail::kDefaultAspect);
		SVec focus = actor;
		{
			int n = 0; SVec sum = { 0, 0, 0 };
			for (size_t i = 0; i < m_view.selected_nodes.size(); ++i)
			{
				const int r = RowIndexOf(m_view.selected_nodes[i]);
				if (r < 0 || m_rows[r].tick < 0 || (size_t)m_rows[r].tick >= m.SampleCount()) continue;
				sum = Add(sum, V3(m.Sample((size_t)m_rows[r].tick).pos)); ++n;
			}
			if (n) focus = Scale(sum, 1.f / n);
		}
		m_camera.Update(m_view.camera, ci, m_view.camera == eCameraFollow ? follow : actor, actor_yaw, actor_pitch, focus);
	}

	// 2. The layout. First person: the top bar and the timeline only.
	{
		SViewState lv = m_view;
		if (first_person) { lv.show_outline = false; lv.show_inspector = false; lv.show_palette = false; lv.show_stats = false; }
		const bool selected = !first_person && !m_view.selected_nodes.empty();
		LayoutPanels(sw, sh, scale, lv, selected, m_rects);
	}
	{
		SVec dir, up, right;
		m_camera.Vectors(dir, up, right);
		const float aspect = sh > 0 ? sw / sh : camera_detail::kDefaultAspect;
		m_frame.view = LookTo(m_camera.Pose().position, dir, up);
		m_frame.proj = Perspective(VerticalFovDeg(m_camera.Pose().fov_deg, aspect), aspect, kShellNearM, kShellFarM);
		m_frame.eye = m_camera.Pose().position; m_frame.right = right; m_frame.up = up;
		m_frame.screen_w = sw; m_frame.screen_h = sh;
		m_frame.world_rect = m_rects.world;
	}

	// 3. The world layer, then the panels.
	const bool menu_was_open = m_view.menu_open || m_leave_confirm != 0 || m_leave_wait >= 0 || m_export_step != 0 || m_st_open;     // the confirm step, the wait, the export dialog and the script text window are the menu's
	m_ctx.BeginFrame(ui_in, atlas);
	m_view.hot_node = -1;
	BuildNodeViews(m, m_rows);
	SFrameContext f = { &m_ctx, m_model, &m_view, &m_rows };
	if (m_reload_toast) { m_reload_toast = false; PanelToast(f, "drag cancelled: the session reloaded", 2); }
	m_3d.Clear();
	m_hover_tick = -1; m_hover_place_tick = -1;
	UpdateComparison(f);
	if (!first_person && m_query)
	{
		SWorldResult wr;
		BuildWorld(f, m_frame, *m_query, m_drag, m_3d, wr);
		if (wr.focus) { const SVec c = V3(wr.focus_center); m_camera.Focus(c, wr.focus_radius); }
		if (wr.hover_tick >= 0) { m_hover_tick = wr.hover_tick; m_hover_place_tick = wr.hover_tick; }
		BuildNodeViews(m, m_rows);
	}
	const ETopBarAction bar = TopBar(f, m_rects.top_bar);
	int outline_clicked = -1;
	if (!first_person)
	{
		int from = -1, to = -1;
		outline_clicked = OutlinePanel(f, m_rects.outline, from, to);
		if (PanelState().script_text_clicked) { PanelState().script_text_clicked = false; if (!m_st_open) OpenScriptText(); }
		if (from >= 0 && to >= 0)
		{
			std::vector<int> old_nodes(m_rows.size());
			for (size_t i = 0; i < m_rows.size(); ++i) old_nodes[i] = m_rows[i].node;
			const int from_index = RowIndexOf(from), to_index = RowIndexOf(to);
			std::vector<SEdit> edits;
			bool stopped = false;
			// A gate that leaves its place gives its ticks to the wait that follows; while they are not
			// simulated yet the move is refused (as a placing there would be).
			const bool known = CostGivenBackEdits(*m_model, std::vector<int>(1, from), edits, &stopped);
			if (!known) PanelToast(f, stopped ? kPlaceStoppedText : kPlacePendingText, 0);
			edits.push_back(MakeEdit(eEditMoveNode, from, to));
			const bool moved = known && ApplyPanelEdits(f, edits);
			BuildNodeViews(m, m_rows);
			if (moved) ReorderSelection(old_nodes, from_index, to_index);     // the moved row stays selected at its new place
		}
	}
	STimelineResult tl;
	TimelinePanel(f, m_rects.timeline, tl);
	if (!first_person)
	{
		int double_clicked = -1;
		PalettePanel(f, m_rects.palette, m_drag, double_clicked);
		InspectorPanel(f, m_rects.inspector, &m_drag);
		StatsPanel(f, m_rects.stats);
	}
	CloseGroups(!first_person && Width(m_rects.inspector) > 0 && Height(m_rects.inspector) > 0, !first_person && m_query != 0);
	BuildNodeViews(m, m_rows);
	ToastLayer(f, m_rects.toasts, ui_in.time);
	const EMenuAction menu = MainMenuPopup(f);
	LeaveConfirmPopup(f);
	LeaveWaitPopup(f);
	ExportPopup(f);
	ScriptTextPopup(f);

	// The hint of a script that is nothing but its start (X9), above the palette.
	bool start_still = m_rows.size() == 1;
	if (start_still)
	{
		std::vector<SNode> nodes; std::vector<SNodeState> states;
		BuildNodes(m.Document(), nodes); DeriveStates(m.Document(), nodes, states);
		const unsigned moving = (1u << (tasg::opHoldForward - 1)) | (1u << (tasg::opHoldBack - 1)) | (1u << (tasg::opHoldMoveLeft - 1)) | (1u << (tasg::opHoldMoveRight - 1));
		if (!states.empty() && (states[0].holds & moving)) start_still = false;       // the actor is going already
	}
	if (!first_person && start_still && !m_view.panels_hidden && Width(m_rects.world) > 0)
	{
		static const char* const kHint = "Hold a movement key on the start node to get the actor going";
		CDrawList& d = m_ctx.Draw();
		const float bottom = Height(m_rects.palette) > 0 ? m_rects.palette.y0 : Height(m_rects.timeline) > 0 ? m_rects.timeline.y0 : m_rects.world.y1;
		const float h = m_ctx.Px(kShellHintH), pad = m_ctx.Px(kShellHintPadX), dot = m_ctx.Px(kShellHintDotR), dot_gap = m_ctx.Px(kShellHintDotGap);
		float w = Snap(d.TextWidth(eFontBody, kHint) + pad * 2 + dot * 2 + dot_gap);
		if (w > Width(m_rects.world)) w = Width(m_rects.world);
		const float cx = (m_rects.world.x0 + m_rects.world.x1) * 0.5f;
		const SRect pill = MakeRect(Snap(cx - w * 0.5f), bottom - m_ctx.Px(kShellHintGap) - h, w, h);
		d.Shadow(pill, h * 0.5f, m_ctx.Px(kShadowSize), kShadow);
		d.RoundRect(pill, h * 0.5f, kPanelFill);
		d.RoundRectLine(pill, h * 0.5f, m_ctx.Px(kShellHintEdgePx) < 1 ? 1 : m_ctx.Px(kShellHintEdgePx), WithAlpha(kStart, kShellHintEdgeAlpha));
		d.Circle(pill.x0 + pad + dot, Snap((pill.y0 + pill.y1) * 0.5f), dot, kStart);
		Label(m_ctx, MakeRect(pill.x0 + pad + dot * 2 + dot_gap, pill.y0, Width(pill) - pad * 2 - dot * 2 - dot_gap, h), eFontBody, kText, kHint);
	}

	// 4. Drops and armed clicks on the outline and the timeline; the timeline's own reports.
	Drops(f, outline_clicked);
	Timeline(f, tl);
	if (!menu_was_open && !m_view.menu_open) m_menu_tick = m_hover_place_tick;  // "Set work range end here" of the menu: on the timeline also beyond the path
	// 5. Key actions, after the panels: KeysTaken() is valid now.
	KeyActions(f, in, menu_was_open);
	// 6. The top bar and the menu, loop playback, the selection.
	if (bar != eTopNone) DoTopBar(f, bar);
	if (menu != eMenuNone) DoMenu(f, menu);
	BuildNodeViews(m, m_rows);
	LoopPlayback();
	KeepSelection();
	if (m_rows.size() == 1 && m_view.selected_nodes.empty()) m_view.selected_nodes.assign(1, 0);   // X9: the start's inspector is open

	Tooltips(m_ctx);
	m_ctx.EndFrame();
	m_keys_taken_last = m_ctx.KeysTaken();

	out.camera = m_camera.Pose();
	out.use_actor_camera = m_view.camera == eCameraFirstPerson;
	out.hide_hud = !out.use_actor_camera;
	out.hide_body = !m.ActorAtPlayhead();
	out.hide_overlays = out.use_actor_camera;
	out.hide_hud_map = out.use_actor_camera && !m_view.panels_hidden;
	out.close_request = m_close_request;
}

int CEditorShell::RowIndexOf(int node) const
{
	for (size_t i = 0; i < m_rows.size(); ++i) if (m_rows[i].node == node) return (int)i;
	return -1;
}

int CEditorShell::SelectedRowIndex() const
{
	if (m_view.selected_nodes.empty()) return -1;
	return RowIndexOf(m_view.selected_nodes[0]);
}

// ---------------------------------------------------------------------------------------------
// Keys
// ---------------------------------------------------------------------------------------------
void CEditorShell::KeyActions(SFrameContext& f, const SShellInput& in, bool menu_was_open)
{
	// A drag or an armed tile took Esc at the start of the frame (and a drag every other key).
	const bool taken = m_ctx.KeysTaken();
	for (int i = 0; i < in.keys_pressed_count && i < 8; ++i)
	{
		const char* name = in.keys_pressed[i];
		if (!name || !*name) continue;
		if (!strcmp(name, "kESCAPE"))
		{
			// Esc: a text field first, then the open menu, and only then the menu opens.
			if (taken || menu_was_open) continue;
			m_view.menu_open = true;
			continue;
		}
		if (taken || menu_was_open || m_view.menu_open || !m_keys) continue;
		const int a = ActionForKey(*m_keys, name, in.ui.ctrl);
		if (a < 0 || ActionInfo((EEditorAction)a).hold) continue;
		DoAction(f, a);
		BuildNodeViews(*m_model, m_rows);
	}
}

void CEditorShell::PlayFrom(unsigned tick, float speed)
{
	if (speed < 0) speed = m_model->PlaySpeed();
	m_model->Seek(tick);
	// Stop returns to the tick play was asked from: a seek is a request, so the model's playhead may
	// not be there yet.
	const size_t count = m_model->SampleCount();
	m_view.play_started_at = count && tick >= count ? (unsigned)(count - 1) : tick;
	m_model->Play(speed);
}

void CEditorShell::DoAction(SFrameContext& f, int action)
{
	IEditorModel& m = *m_model;
	const size_t count = m.SampleCount();
	const int row = SelectedRowIndex();
	const int sel_node = row >= 0 ? m_rows[row].node : -1;
	switch (action)
	{
	case eActFocus: FocusSelection(); break;
	case eActCameraFree: m_view.camera = eCameraFree; break;
	case eActCameraFollow: m_view.camera = eCameraFollow; break;
	case eActCameraFirstPerson: m_view.camera = eCameraFirstPerson; break;
	case eActCameraTop: m_view.camera = eCameraTop; break;
	case eActToggleSnap: m_view.snap_on = !m_view.snap_on; break;
	case eActNextSnap: m_view.snap = m_view.snap == eSnapGrid || m_view.snap == eSnapOff ? eSnapPath : (ESnapMode)(m_view.snap + 1); m_view.snap_on = true; break;
	case eActToggleOutline: m_view.show_outline = !m_view.show_outline; break;
	case eActToggleInspector: m_view.show_inspector = !m_view.show_inspector; break;
	case eActToggleStats: m_view.show_stats = !m_view.show_stats; break;
	case eActTogglePalette: m_view.show_palette = !m_view.show_palette; break;
	case eActHidePanels: m_view.panels_hidden = !m_view.panels_hidden; break;
	// Play or pause ends a live run (its button shows "stop" then): the playhead returns to where it started.
	case eActPlayPause: if (m.LiveRunning() || m.Playing()) m.Pause(); else PlayFrom(m.Playhead()); break;
	case eActStepForward: m.Step(1); break;
	case eActStepBack: m.Step(-1); break;
	case eActStep10Forward: m.Step(10); break;
	case eActStep10Back: m.Step(-10); break;
	case eActNextNode: case eActPrevNode:
	{
		// From the selected row to the next or previous row on the path (rows that share a tick
		// are reached one by one); without a selection, from the playhead's tick.
		if (row >= 0)
		{
			const int step = action == eActNextNode ? 1 : -1;
			for (int i = row + step; i >= 0 && i < (int)m_rows.size(); i += step)
				if (m_rows[i].tick >= 0) { SelectRow(f, m_rows[i].node, true); break; }
			break;
		}
		const int ph = (int)m.Playhead();
		int best = -1;
		for (size_t i = 0; i < m_rows.size(); ++i)
		{
			const int t = m_rows[i].tick;
			if (t < 0) continue;
			if (action == eActNextNode ? (t > ph && (best < 0 || t < m_rows[best].tick)) : (t < ph && (best < 0 || t > m_rows[best].tick))) best = (int)i;
		}
		if (best >= 0) SelectRow(f, m_rows[best].node, true);
		break;
	}
	case eActToStart: m.Seek(0); break;
	case eActToEnd: if (count) m.Seek((unsigned)(count - 1)); break;
	case eActLiveRun: m.LiveRun(0); break;
	case eActVerify: m.Verify(); break;
	case eActDelete: DeleteSelection(f); break;
	case eActUndo: case eActRedo:
		// The selection goes back with the document: the one that belonged to the text it is back at.
		UndoRedo(action == eActUndo);
		break;
	case eActSave: { std::string error; if (!m.Save(&error)) PanelToast(f, "Cannot save: " + error, 3); break; }
	case eActCopy: CopySelection(f, m_clip); break;
	case eActPaste: Paste(f, m_clip); break;
	case eActDuplicate: { std::vector<SRowCopy> clip; CopySelection(f, clip); Paste(f, clip); break; }
	case eActInsertGate: case eActInsertTimer:
		if (m_hover_place_tick >= 0) PlaceAtTick(f, action == eActInsertGate ? eElGate : eElTimerSteps, m_hover_place_tick);
		else PanelToast(f, "Point at the trail or the timeline to insert there", 0);
		break;
	case eActAddJump: case eActAddStrafeJump:
	{
		std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
		const int node = sel_node >= 0 ? sel_node : (int)nodes.size() - 1;
		if (node >= 0) PlaceOnNode(f, action == eActAddJump ? eElJump : eElStrafeJump, node);
		break;
	}
	case eActToggleStrafebot: ToggleStrafebot(f); break;
	case eActToggleForward: case eActToggleBack: case eActToggleLeft: case eActToggleRight:
	{
		static const int kElements[4] = { eElForward, eElBack, eElMoveLeft, eElMoveRight };
		if (sel_node >= 0) ApplyElementOnNode(f, kElements[action - eActToggleForward], sel_node);
		break;
	}
	case eActYawFineMinus: NudgeYaw(f, -0.1f); break;
	case eActYawFinePlus: NudgeYaw(f, 0.1f); break;
	case eActYawCoarseMinus: NudgeYaw(f, -1.f); break;
	case eActYawCoarsePlus: NudgeYaw(f, 1.f); break;
	case eActTimerMinus: NudgeTimer(f, -1); break;
	case eActTimerPlus: NudgeTimer(f, 1); break;
	case eActStopReturn: m.Pause(); m.Seek(m_view.play_started_at); break;
	case eActPlayFromSelection: if (row >= 0 && m_rows[row].tick >= 0) PlayFrom((unsigned)m_rows[row].tick); break;
	case eActLoopSelection:
		m_view.loop_selection = !m_view.loop_selection;
		if (m_view.loop_selection && row >= 0 && m_rows[row].tick >= 0) PlayFrom((unsigned)m_rows[row].tick, 1.f);       // X11: the loop runs at real time
		break;
	case eActSelectAll:
		m_view.selected_nodes.clear();
		for (size_t i = 0; i < m_rows.size(); ++i) if (m_rows[i].node != 0) m_view.selected_nodes.push_back(m_rows[i].node);
		break;
	case eActBookmarkLoad1: case eActBookmarkLoad2: case eActBookmarkLoad3: case eActBookmarkLoad4:
	case eActBookmarkSave1: case eActBookmarkSave2: case eActBookmarkSave3: case eActBookmarkSave4:
		{
			const bool save = action >= eActBookmarkSave1;
			const int slot = action - (save ? eActBookmarkSave1 : eActBookmarkLoad1) + 1;
			std::string text, error;
			char toast[64];
			if (save ? SaveBookmark(slot, text, error) : LoadBookmark(slot, text, error))
			{
				snprintf(toast, sizeof(toast), save ? "Camera bookmark %d saved" : "Camera bookmark %d", slot);
				PanelToast(f, toast, 0);
			}
			else PanelToast(f, error, 2);
		}
		break;
	default: break;
	}
}

bool CEditorShell::SaveBookmark(int slot, std::string& out_text, std::string& out_error)
{
	if (!m_model || slot < 1 || slot > 4) { out_error = "a camera bookmark is 1 to 4"; return false; }
	const SCameraPose& p = m_camera.Pose();
	const float kToDeg = 180.f / 3.14159265f;
	char value[128], edit_text[160];
	snprintf(value, sizeof(value), "%.3f,%.3f,%.3f,%.3f,%.3f", p.position.x, p.position.y, p.position.z, p.yaw * kToDeg, p.pitch * kToDeg);
	snprintf(edit_text, sizeof(edit_text), "camera_%d=%s", slot, value);
	std::string error;
	if (!m_model->ChangeQuietlyAsStep(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, edit_text), &error))
	{
		out_error = "Camera bookmark not saved: " + (error.empty() ? std::string("the script refuses it") : error);
		return false;
	}
	out_text = value;
	return true;
}

bool CEditorShell::LoadBookmark(int slot, std::string& out_text, std::string& out_error)
{
	char key[16], message[48];
	snprintf(key, sizeof(key), "camera_%d", slot);
	snprintf(message, sizeof(message), "No camera bookmark %d", slot);
	if (!m_model || slot < 1 || slot > 4) { out_error = message; return false; }
	const SDocument& doc = m_model->Document();
	for (size_t i = 0; i < doc.editor.size(); ++i)
	{
		const std::string& name = doc.editor[i].first;
		if (name.size() != strlen(key)) continue;
		bool same = true;
		for (size_t k = 0; k < name.size() && same; ++k) same = tolower((unsigned char)name[k]) == key[k];
		if (!same) continue;
		float x, y, z, yaw, pitch;
		if (sscanf(doc.editor[i].second.c_str(), "%f,%f,%f,%f,%f", &x, &y, &z, &yaw, &pitch) != 5) break;
		SCameraPose p = m_camera.Pose();
		p.position.x = x; p.position.y = y; p.position.z = z;
		const float kToRad = 3.14159265f / 180.f;
		p.yaw = yaw * kToRad; p.pitch = pitch * kToRad;
		m_view.camera = eCameraFree;
		m_camera.SetPose(p);
		out_text = doc.editor[i].second;
		return true;
	}
	out_error = message;
	return false;
}

void CEditorShell::DoTopBar(SFrameContext& f, ETopBarAction action)
{
	switch (action)
	{
	case eTopToStart: DoAction(f, eActToStart); break;
	case eTopStepBack: DoAction(f, eActStepBack); break;
	case eTopPlayPause: DoAction(f, eActPlayPause); break;
	case eTopStepForward: DoAction(f, eActStepForward); break;
	case eTopToEnd: DoAction(f, eActToEnd); break;
	case eTopStop: DoAction(f, eActStopReturn); break;
	case eTopLoop: DoAction(f, eActLoopSelection); break;
	case eTopVerify: DoAction(f, eActVerify); break;
	case eTopLiveRun: DoAction(f, eActLiveRun); break;
	case eTopSave: DoAction(f, eActSave); break;
	case eTopUndo: DoAction(f, eActUndo); break;
	case eTopRedo: DoAction(f, eActRedo); break;
	case eTopMenu: m_view.menu_open = !m_view.menu_open; break;
	case eTopCycleSnap:
		if (!m_view.snap_on) { m_view.snap_on = true; m_view.snap = eSnapPath; }
		else if (m_view.snap == eSnapGrid) m_view.snap_on = false;
		else m_view.snap = (ESnapMode)(m_view.snap + 1);
		break;
	case eTopCycleCamera: m_view.camera = (ECameraMode)((m_view.camera + 1) % 4); break;
	// The speed chip sets the pace and starts nothing (play under way goes on at it).
	case eTopCycleSpeed: m_model->SetPlaySpeed(NextPlaySpeed(m_model->PlaySpeed())); break;
	default: break;
	}
}

void CEditorShell::DoMenu(SFrameContext& f, EMenuAction action)
{
	std::string error;
	switch (action)
	{
	case eMenuResume: break;
	// The exits go where their names say: "Save and exit to browser" and "Exit without saving" to the
	// browser (Close 0), "Main menu" to the main menu (Close 1), whatever opened the session.
	case eMenuSaveExit: SaveAndLeave(f, 0); break;
	// Listed only while the last save was refused for a change of the file outside the editor.
	case eMenuSaveOver: if (!m_model->SaveOver(&error)) PanelToast(f, "Cannot save: " + error, 3); break;
	// With unsaved edits the menu asks first (LeaveConfirmPopup, from the next frame on).
	case eMenuExitNoSave: if (m_model->Dirty()) m_leave_confirm = 1; else m_close_request = 0; break;
	case eMenuMainMenu: if (m_model->Dirty()) m_leave_confirm = 2; else m_close_request = 1; break;
	// Opens the export dialog with the level's default name (ExportPopup, from the next frame on).
	case eMenuExportScript:
		{
			SInfoView info;
			m_model->Info(info);
			Utf8ToCp1251(ExportDefaultName(info.level_name), m_export_name);
			m_export_step = 1; m_export_focus = true;
			m_export_failure.clear(); m_export_w = 0;
			m_export_checked = m_export_name;                   // the first lookup is made here, so that the first frame shows the folder
			std::string name_utf8;
			Cp1251ToUtf8(m_export_name, name_utf8);
			m_export_valid = m_model->ExportLookup(name_utf8, m_export_view);
			m_view.menu_open = false;
		}
		break;
	case eMenuClearScript: ClearScript(f); break;
	case eMenuImportMarkers:
		{
			// One undo step; the toast says how many came in and why the others did not.
			SMarkerImport import;
			std::string summary;
			const bool any = ImportMarkerZones(*m_model, import, summary);
			PanelToast(f, summary, any ? 0 : 2);
		}
		break;
	case eMenuSetWorkEnd:
	{
		// At the tick that was hovered (timeline or world) when the menu opened, else at the playhead; not
		// clamped to the path, which may end at the work end it is to move.
		m_model->SetWorkEnd(m_menu_tick >= 0 ? (unsigned)m_menu_tick : m_model->Playhead());
		break;
	}
	case eMenuRemoveWorkEnd: m_model->SetWorkEnd(UINT_MAX); break;
	case eMenuDuplicateVariant: PanelToast(f, "Duplicate as variant is available from the project browser", 0); break;
	case eMenuAssignSave: PanelToast(f, "Assign save is available from the project browser", 0); break;
	case eMenuSettings: m_view.menu_open = true; m_view.settings_open = true; break;     // the settings page, inside the menu's panel
	case eMenuPrediction: m_model->SetLivePrediction(!m_model->LivePrediction()); break;     // frozen or live (plan 3 Task 9)
	// Stops the live run (as its stop button and play or pause do): the playhead returns to where it started.
	case eMenuStopLiveRun: if (m_model->LiveRunning()) m_model->Pause(); break;
	default:
	{
		const ETopBarAction bar = TopBarActionOf(action);
		if (bar != eTopNone) DoTopBar(f, bar);
		break;
	}
	}
}

int CEditorShell::LeaveConfirm() const { return m_leave_confirm; }

void CEditorShell::StartIntro() { m_started = false; }

void CEditorShell::SetWorldQuery(IWorldQuery* query) { m_query = query; }

// The confirm step before leaving with unsaved edits: a panel in the middle of the screen over a shade
// of the whole screen (the play test's P19), the question, the line under it, then the buttons in a row.
// Esc, Cancel and a press outside the panel return to the menu; Discard leaves without saving; Save and
// leave saves first and stays when the save fails.
void CEditorShell::LeaveConfirmPopup(SFrameContext& f)
{
	using namespace ui;
	if (!m_leave_confirm || !m_model) { m_leave_confirm = 0; return; }
	using namespace ui::widgets_detail;
	CContext& c = m_ctx;
	const SInput& in = c.Input();
	CDrawList& d = c.Overlay();
	// A panel in the middle of the screen with the whole question (play test P19: a drop-down in the
	// corner cut it), over a shade of the whole screen, which takes the pointer from everything under it.
	static const char* const kExitButtons[2] = { "Discard and exit", "Cancel" };
	static const char* const kLeaveButtons[3] = { "Save and leave", "Discard and leave", "Cancel" };
	static const char* const kLine = "Unsaved changes will be lost.";
	const bool exit = m_leave_confirm == 1;
	const char* const title = exit ? "Exit to the project browser without saving?" : "Leave to the main menu?";
	const char* const* buttons = exit ? kExitButtons : kLeaveButtons;
	const int count = exit ? 2 : 3;
	const float pad = c.Px(kLeavePanelPad), gap = c.Px(kLeaveButtonGap);
	const float button_h = ButtonHeightAtLeast(c, c.Px(kButtonH));
	float button_w[3], buttons_w = 0;
	for (int i = 0; i < count; ++i)
	{
		button_w[i] = Snap(d.TextWidth(eFontSmall, buttons[i]) + c.Px(kPadX) * 2);
		buttons_w += button_w[i] + (i ? gap : 0.f);
	}
	const float title_w = d.TextWidth(eFontTitle, title), line_w = d.TextWidth(eFontBody, kLine);
	float w = c.Px(kLeavePanelMinW);
	if (title_w + pad * 2 > w) w = Snap(title_w + pad * 2);
	if (line_w + pad * 2 > w) w = Snap(line_w + pad * 2);
	if (buttons_w + pad * 2 > w) w = Snap(buttons_w + pad * 2);
	if (w > in.screen_w - c.Px(kGap) * 2) w = Snap(in.screen_w - c.Px(kGap) * 2);
	const float title_h = d.LineHeight(eFontTitle), line_h = d.LineHeight(eFontBody);
	const float h = Snap(pad * 2 + title_h + c.Px(kLeaveLineGap) + line_h + c.Px(kLeaveButtonsTop) + button_h);
	const SRect r = MakeRect(Snap((in.screen_w - w) * 0.5f), Snap((in.screen_h - h) * 0.5f), w, h);
	const SRect screen = MakeRect(0, 0, in.screen_w, in.screen_h);
	int chosen = -1;
	bool cancel = false;
	for (int k = 0; k < in.key_count; ++k) if (in.keys[k] == eKeyEscape) { cancel = true; c.UseKeys(); }
	if (in.pressed[0] && !(in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y))) cancel = true;
	if (!cancel)
	{
		d.Rect(screen, kLeaveShade);
		c.BlockOverlay(screen);
		const float radius = c.Px(kRadiusPanel);
		d.Shadow(r, radius, c.Px(kShadowSize), kShadow);
		d.RoundRect(r, radius, kMenuFill);
		d.RoundRectLine(r, radius, 1, kWidget);
		TextFit(c, d, eFontTitle, MakeRect(r.x0 + pad, r.y0 + pad, w - pad * 2, title_h), -1, kText, title);
		TextFit(c, d, eFontBody, MakeRect(r.x0 + pad, r.y0 + pad + title_h + c.Px(kLeaveLineGap), w - pad * 2, line_h), -1, kTextDim, kLine);
		SToolkitState& st = c.Toolkit();
		const bool was_overlay = st.overlay_layer;
		st.overlay_layer = true;
		c.PushId(exit ? "leave confirm exit" : "leave confirm main menu");
		float x = r.x1 - pad - buttons_w;
		const float y = r.y1 - pad - button_h;
		for (int i = 0; i < count; ++i)
		{
			const SRect b = MakeRect(x, y, button_w[i], button_h);
			x += button_w[i] + gap;
			const Id id = c.MakeId(buttons[i]);
			bool hovered = false, held = false;
			if (c.Behave(id, b, hovered, held)) chosen = i;
			const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
			const float corner = c.Px(kRadiusWidget);
			d.RoundRect(b, corner, HotFill(kWidget, hot));
			if (held && hovered) d.RoundRect(b, corner, kPressShade);
			TextFit(c, d, eFontSmall, Inset(b, c.Px(kPadX) * 0.5f), 0, kText, buttons[i]);
		}
		c.PopId();
		st.overlay_layer = was_overlay;
		if (chosen < 0) return;
	}
	m_leave_confirm = 0;
	const char* picked = chosen >= 0 ? buttons[chosen] : "Cancel";
	std::string error;
	// An explicit discard removes the session's own recovery copy too (kCloseDiscard).
	if (!strcmp(picked, "Discard and exit")) m_close_request = 0 | kCloseDiscard;
	else if (!strcmp(picked, "Discard and leave")) m_close_request = 1 | kCloseDiscard;
	else if (!strcmp(picked, "Save and leave")) SaveAndLeave(f, 1);
	else m_view.menu_open = true;                              // Cancel, Esc or a press outside: back to the menu
}

int CEditorShell::LeaveWaiting() const { return m_leave_wait; }

bool CEditorShell::ScriptTextOpen() const { return m_st_open; }
int CEditorShell::ExportStep() const { return m_export_step; }

// The save key's save, then leave: at once, or, while the save waits for its verification (verify on
// save), after the verdict is stored (LeaveWaitPopup). A failed save stays, with its error.
void CEditorShell::SaveAndLeave(SFrameContext& f, int how)
{
	std::string error;
	if (!m_model->Save(&error)) { PanelToast(f, "Cannot save: " + error, 3); return; }
	if (m_model->SaveVerifying()) { m_leave_wait = how; m_view.menu_open = false; }
	else m_close_request = how;
}

// While the save's verification runs: the line and "Leave now" in the menu's panel at its place. The
// session leaves by itself when the verdict is stored; "Leave now" and Esc leave at once (the file
// then stores no verification); a press outside keeps waiting.
void CEditorShell::LeaveWaitPopup(SFrameContext& f)
{
	using namespace ui;
	(void)f;
	if (m_leave_wait < 0 || !m_model) { m_leave_wait = -1; return; }
	if (!m_model->SaveVerifying()) { m_close_request = m_leave_wait; m_leave_wait = -1; return; }
	CContext& c = m_ctx;
	const SInput& in = c.Input();
	bool esc = false;
	for (int k = 0; k < in.key_count && k < 8; ++k) if (in.keys[k] == eKeyEscape) esc = true;
	static const char* const kItems[2] = { "Verifying the saved script...", "Leave now" };
	static const bool kOn[2] = { false, true };
	float w = c.Px(kMenuMinW);
	for (int i = 0; i < 2; ++i)
	{
		const float need = c.Draw().TextWidth(eFontSmall, kItems[i]) + c.Px(kPadX) * 2 + c.Px(kMenuPad) * 2;
		if (need > w) w = Snap(need);
	}
	const float x = in.screen_w - c.Px(kGap) - w, y = TopBarHeight(in.scale) + c.Px(kTopBarMenuDrop);
	bool open = true;
	const int chosen = Menu(c, "leave wait", x, y, kItems, 2, open, kOn);
	if (chosen == 1 || (!open && esc)) { m_close_request = m_leave_wait; m_leave_wait = -1; }
}

// The export dialog (the menu's "Export script"), as the leave question is drawn: a panel in the middle
// of the screen over a shade of the whole screen. Step 1 asks for the file's name in a text field, with
// the export folder above it and below it what the name stands for (refused, a file that exists, a new
// file); Enter or Export writes, and asks the step 2 question first when the file exists already. Esc,
// Cancel and a press outside the panel return to the menu. Step 2 asks before writing over a file (a
// click, not Enter); Back, Esc and a press outside return to step 1. The text field's focus is given up
// on every way out of step 1, as a focused field that is not drawn would keep the editor's keys taken.
void CEditorShell::ExportPopup(SFrameContext& f)
{
	using namespace ui;
	if (m_export_step == 0 || !m_model) { m_export_step = 0; return; }
	using namespace ui::widgets_detail;
	CContext& c = m_ctx;
	const SInput& in = c.Input();
	CDrawList& d = c.Overlay();
	SToolkitState& st = c.Toolkit();
	bool esc = false, enter = false;
	for (int k = 0; k < in.key_count; ++k)
	{
		if (in.keys[k] == eKeyEscape) esc = true;
		if (in.keys[k] == eKeyEnter) enter = true;
	}
	const bool step_one = m_export_step == 1;
	c.PushId(step_one ? "export name" : "export overwrite");
	const Id field_id = c.MakeId("name");
	c.PopId();
	const float pad = c.Px(kLeavePanelPad), gap = c.Px(kLeaveButtonGap), line_gap = c.Px(kLeaveLineGap);
	const float button_h = ButtonHeightAtLeast(c, c.Px(kButtonH));
	const float title_h = d.LineHeight(eFontTitle), line_h = d.LineHeight(eFontBody), small_h = d.LineHeight(eFontSmall);
	static const char* const kNameButtons[2] = { "Export", "Cancel" };
	static const char* const kOverwriteButtons[2] = { "Overwrite", "Back" };
	const char* const* buttons = step_one ? kNameButtons : kOverwriteButtons;
	float button_w[2], buttons_w = 0;
	for (int i = 0; i < 2; ++i)
	{
		button_w[i] = Snap(d.TextWidth(eFontSmall, buttons[i]) + c.Px(kPadX) * 2);
		buttons_w += button_w[i] + (i ? gap : 0.f);
	}
	// The texts, in the toolkit's Windows-1251.
	std::string title, line, folder_line, status;
	Color tone = kTextDim;
	if (step_one)
	{
		title = "Export script";
		Utf8ToCp1251("Into " + m_export_view.folder, folder_line);
		shell_detail::ExportStatus(m_export_valid, m_export_view, m_export_failure, status, tone);   // as of the last lookup: the panel fits it
	}
	else
	{
		Utf8ToCp1251("Overwrite " + m_export_view.file + "?", title);
		line = "Its contents will be replaced with the script as it is now.";
	}
	const float field_h = Height(AtLeastText(c, MakeRect(0, 0, 10, c.Px(kFieldH)), eFontSmall));
	const float title_w = d.TextWidth(eFontTitle, title.c_str()), line_w = d.TextWidth(eFontBody, line.c_str());
	float w = c.Px(step_one ? kExportPanelMinW : kLeavePanelMinW);
	if (title_w + pad * 2 > w) w = Snap(title_w + pad * 2);
	if (line_w + pad * 2 > w) w = Snap(line_w + pad * 2);
	if (buttons_w + pad * 2 > w) w = Snap(buttons_w + pad * 2);
	if (step_one)
	{
		const float folder_w = d.TextWidth(eFontBody, folder_line.c_str()), status_w = d.TextWidth(eFontSmall, status.c_str());
		if (folder_w + pad * 2 > w) w = Snap(folder_w + pad * 2);
		if (status_w + pad * 2 > w) w = Snap(status_w + pad * 2);
		if (m_export_w > w) w = m_export_w;
	}
	if (w > in.screen_w - c.Px(kGap) * 2) w = Snap(in.screen_w - c.Px(kGap) * 2);
	if (step_one) m_export_w = w;
	float h = pad * 2 + title_h + line_gap;
	if (step_one) h += line_h + line_gap + field_h + c.Px(kExportFieldGap) + small_h;
	else h += line_h;
	h = Snap(h + c.Px(kLeaveButtonsTop) + button_h);
	const SRect r = MakeRect(Snap((in.screen_w - w) * 0.5f), Snap((in.screen_h - h) * 0.5f), w, h);
	const SRect screen = MakeRect(0, 0, in.screen_w, in.screen_h);
	bool cancel = esc;
	if (esc) c.UseKeys();
	if (in.pressed[0] && !(in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y))) cancel = true;
	bool primary = false;                                       // Export or Enter in step 1, Overwrite in step 2
	if (!cancel)
	{
		d.Rect(screen, kLeaveShade);
		c.BlockOverlay(screen);
		const float radius = c.Px(kRadiusPanel);
		d.Shadow(r, radius, c.Px(kShadowSize), kShadow);
		d.RoundRect(r, radius, kMenuFill);
		d.RoundRectLine(r, radius, 1, kWidget);
		const float inner_w = w - pad * 2;
		float y = r.y0 + pad;
		TextFit(c, d, eFontTitle, MakeRect(r.x0 + pad, y, inner_w, title_h), -1, kText, title.c_str());
		y += title_h + line_gap;
		const bool was_overlay = st.overlay_layer;
		st.overlay_layer = true;
		c.PushId(step_one ? "export name" : "export overwrite");
		bool name_valid = m_export_valid;
		if (step_one)
		{
			TextFit(c, d, eFontBody, MakeRect(r.x0 + pad, y, inner_w, line_h), -1, kTextDim, folder_line.c_str());
			y += line_h + line_gap;
			if (m_export_focus) { c.SetFocus(field_id); m_export_focus = false; }
			const bool done = TextField(c, MakeRect(r.x0 + pad, y, inner_w, field_h), "name", m_export_name, 64);
			y += field_h + c.Px(kExportFieldGap);
			// The name as it stands now: what is being typed while the field is open, else the committed text.
			const bool typing = c.Focused(field_id) && !st.edit_fresh;
			const std::string live = typing ? st.edit_text : m_export_name;
			if (live != m_export_checked)
			{
				if (m_export_checked != "\x01") m_export_failure.clear();       // a new name is a new try (the mark is a lookup that is only forced)
				m_export_checked = live;
				std::string name_utf8;
				Cp1251ToUtf8(live, name_utf8);
				m_export_valid = m_model->ExportLookup(name_utf8, m_export_view);
			}
			name_valid = m_export_valid;
			shell_detail::ExportStatus(m_export_valid, m_export_view, m_export_failure, status, tone);
			TextFit(c, d, eFontSmall, MakeRect(r.x0 + pad, y, inner_w, small_h), -1, tone, status.c_str());
			// TextField also says TRUE when the field only lost its focus (a press on a button): then the value is kept and no more.
			if ((done && enter) || (enter && !c.Focused(field_id))) primary = true;
		}
		else TextFit(c, d, eFontBody, MakeRect(r.x0 + pad, y, inner_w, line_h), -1, kTextDim, line.c_str());
		float x = r.x1 - pad - buttons_w;
		const float by = r.y1 - pad - button_h;
		for (int i = 0; i < 2; ++i)
		{
			const SRect b = MakeRect(x, by, button_w[i], button_h);
			x += button_w[i] + gap;
			const Id id = c.MakeId(buttons[i]);
			const bool dimmed = step_one && i == 0 && !name_valid;
			bool hovered = false, held = false;
			if (!dimmed && c.Behave(id, b, hovered, held)) { if (i == 0) primary = true; else cancel = true; }
			const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
			const float corner = c.Px(kRadiusWidget);
			d.RoundRect(b, corner, HotFill(kWidget, hot));
			if (held && hovered) d.RoundRect(b, corner, kPressShade);
			TextFit(c, d, eFontSmall, Inset(b, c.Px(kPadX) * 0.5f), 0, dimmed ? kTextOff : kText, buttons[i]);
		}
		c.PopId();
		st.overlay_layer = was_overlay;
	}
	if (!cancel && !primary) return;
	std::string utf8, error;
	Cp1251ToUtf8(m_export_checked, utf8);
	if (cancel)
	{
		if (c.Focused(field_id)) c.ClearFocus();
		if (step_one) { m_export_step = 0; m_view.menu_open = true; }                  // back to the menu
		else { m_export_step = 1; m_export_focus = true; m_export_checked = "\x01"; }   // back to the name, looked up again
		return;
	}
	if (step_one)
	{
		if (!m_export_valid) { c.SetFocus(field_id); return; }
		if (m_export_view.exists) { if (c.Focused(field_id)) c.ClearFocus(); m_export_failure.clear(); m_export_step = 2; return; }
		if (m_model->Export(utf8, false, &error))
		{
			if (c.Focused(field_id)) c.ClearFocus();
			PanelToast(f, "Exported to " + m_export_view.path, 1);
			m_export_step = 0;
			return;
		}
		// Refused: the file may have appeared since the lookup, which is the question of step 2.
		m_export_valid = m_model->ExportLookup(utf8, m_export_view);
		if (m_export_valid && m_export_view.exists) { if (c.Focused(field_id)) c.ClearFocus(); m_export_failure.clear(); m_export_step = 2; return; }
		m_export_failure = error;
		PanelToast(f, "Cannot export: " + error, 3);
		c.SetFocus(field_id);
		return;
	}
	if (m_model->Export(utf8, true, &error))
	{
		PanelToast(f, "Exported to " + m_export_view.path, 1);
		m_export_step = 0;
		return;
	}
	m_export_failure = error;
	PanelToast(f, "Cannot export: " + error, 3);
	m_export_step = 1; m_export_focus = true; m_export_checked = "\x01";
}

// The script text window. OpenScriptText takes the document's bytes as they are now (WriteScript),
// shows them in Windows-1251 with '\n' line ends and remembers the line end they had. A read-only
// document, or a script that does not survive the trip to Windows-1251, opens read-only with the note.
void CEditorShell::OpenScriptText()
{
	if (!m_model) return;
	const SDocument& doc = m_model->Document();
	const std::string bytes = WriteScript(doc);
	m_st_eol = bytes.find("\r\n") != std::string::npos ? "\r\n" : "\n";
	std::string shown;
	Utf8ToCp1251(bytes, shown);
	std::string text;
	text.reserve(shown.size());
	for (size_t i = 0; i < shown.size(); ++i)
		if (!(shown[i] == '\r' && i + 1 < shown.size() && shown[i + 1] == '\n')) text += shown[i];
	m_st_area = ui::STextArea();
	m_st_area.text = text; m_st_original = text;
	m_st_failure.clear(); m_st_note.clear(); m_st_failed = false;
	m_st_read_only = false;
	if (doc.read_only)
	{
		m_st_read_only = true;
		Utf8ToCp1251(doc.read_only_reason.empty() ? std::string("The script is read-only") : "Read-only: " + doc.read_only_reason, m_st_note);
	}
	else if (!Cp1251Keeps(bytes))
	{
		m_st_read_only = true;
		m_st_note = "Read-only: the script has characters that Windows-1251 cannot show";
	}
	m_st_open = true; m_st_focus = true;
}

// A modal window of about kScriptTextPanelW x kScriptTextPanelH of the screen over a shade: the title, the
// text area, and a bar with the note (or Ln and Col) at the left and Discard and Save at the right. The
// text area keeps the focus while the window is open, so the editor's keys stay taken. A press outside
// the window does nothing; Esc closes an unchanged text and else says to Save or Discard; Ctrl+S saves.
// Save with an unchanged text closes without a model call. A refused text stays open with the reason.
void CEditorShell::ScriptTextPopup(SFrameContext& f)
{
	using namespace ui;
	if (!m_st_open || !m_model) { m_st_open = false; return; }
	using namespace ui::widgets_detail;
	CContext& c = m_ctx;
	const SInput& in = c.Input();
	CDrawList& d = c.Overlay();
	SToolkitState& st = c.Toolkit();
	const bool changed = m_st_area.text != m_st_original;
	bool esc = false, save_key = false;
	for (int k = 0; k < in.key_count; ++k)
	{
		if (in.keys[k] == eKeyEscape) esc = true;
		if (in.keys[k] == eKeySave) save_key = true;
	}
	const SRect screen = MakeRect(0, 0, in.screen_w, in.screen_h);
	const float gap = c.Px(kGap);
	float w = Snap(in.screen_w * kScriptTextPanelW), h = Snap(in.screen_h * kScriptTextPanelH);
	if (w < c.Px(kScriptTextPanelMinW)) w = c.Px(kScriptTextPanelMinW);
	if (h < c.Px(kScriptTextPanelMinH)) h = c.Px(kScriptTextPanelMinH);
	if (w > in.screen_w - gap * 2) w = Snap(in.screen_w - gap * 2);
	if (h > in.screen_h - gap * 2) h = Snap(in.screen_h - gap * 2);
	const SRect r = MakeRect(Snap((in.screen_w - w) * 0.5f), Snap((in.screen_h - h) * 0.5f), w, h);
	const float pad = c.Px(kScriptTextPad), button_h = ButtonHeightAtLeast(c, c.Px(kButtonH));
	const float title_h = d.LineHeight(eFontTitle), small_h = d.LineHeight(eFontSmall);
	const float bar_h = Snap(button_h > c.Px(kScriptTextBarH) ? button_h : c.Px(kScriptTextBarH));
	const float button_w = c.Px(kScriptTextButtonW), button_gap = c.Px(kLeaveButtonGap);
	bool discard = false, save = save_key && !m_st_read_only;
	c.UseKeys();                                                // the window holds the keys even before the text area has its focus
	if (esc)
	{
		if (!changed) discard = true;
		else { m_st_failure = "Unsaved changes: Save or Discard"; m_st_failed = false; }
	}
	if (!discard)
	{
		d.Rect(screen, kLeaveShade);
		c.BlockOverlay(screen);
		const float radius = c.Px(kRadiusPanel);
		d.Shadow(r, radius, c.Px(kShadowSize), kShadow);
		d.RoundRect(r, radius, kMenuFill);
		d.RoundRectLine(r, radius, 1, kWidget);
		const bool was_overlay = st.overlay_layer;
		st.overlay_layer = true;
		c.PushId("script text");
		const Id area_id = c.MakeId("text");
		TextFit(c, d, eFontTitle, MakeRect(r.x0 + pad, r.y0 + pad, w - pad * 2, title_h), -1, kText, "Script text");
		const float area_y = r.y0 + pad + title_h + c.Px(kLeaveLineGap);
		const float bar_y = r.y1 - pad - bar_h;
		const SRect area = MakeRect(r.x0 + pad, area_y, w - pad * 2, bar_y - c.Px(kLeaveLineGap) - area_y);
		if (!c.Focused(area_id)) c.SetFocus(area_id);            // a press on the shade, the bar or a button takes the focus; the window gives it back
		if (TextArea(c, area, "text", m_st_area, m_st_read_only)) { m_st_failure.clear(); m_st_failed = false; }
		// The bar: the red reason of a refusal (or the Esc hint), else the note, else the caret's line and column.
		std::string note = m_st_failure.empty() ? m_st_note : (m_st_failed ? "Not applied: " + m_st_failure : m_st_failure);
		const Color tone = m_st_failure.empty() ? kTextDim : kError;
		if (note.empty())
		{
			int line = 1, col = 1;
			const int caret = m_st_area.caret < (int)m_st_area.text.size() ? m_st_area.caret : (int)m_st_area.text.size();
			for (int i = 0; i < caret; ++i) { if (m_st_area.text[i] == '\n') { ++line; col = 1; } else ++col; }
			char buf[48];
			sprintf_s(buf, "Ln %d, Col %d", line, col);
			note = buf;
		}
		const float buttons_w = button_w * 2 + button_gap;
		TextFit(c, d, eFontSmall, MakeRect(r.x0 + pad, bar_y + (bar_h - small_h) * 0.5f, w - pad * 2 - buttons_w - button_gap, small_h), -1, tone, note.c_str());
		static const char* const kButtons[2] = { "Discard", "Save" };
		float x = r.x1 - pad - buttons_w;
		for (int i = 0; i < 2; ++i)
		{
			const SRect b = MakeRect(x, bar_y + (bar_h - button_h) * 0.5f, button_w, button_h);
			x += button_w + button_gap;
			const Id id = c.MakeId(kButtons[i]);
			const bool dimmed = i == 1 && m_st_read_only;
			bool hovered = false, held = false;
			if (!dimmed && c.Behave(id, b, hovered, held)) { if (i == 0) discard = true; else save = true; }
			const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
			const float corner = c.Px(kRadiusWidget);
			d.RoundRect(b, corner, HotFill(kWidget, hot));
			if (held && hovered) d.RoundRect(b, corner, kPressShade);
			TextFit(c, d, eFontSmall, Inset(b, c.Px(kPadX) * 0.5f), 0, dimmed ? kTextOff : kText, kButtons[i]);
		}
		c.PopId();
		st.overlay_layer = was_overlay;
		c.UseKeys();
		if (!discard && !save) return;
	}
	if (discard) { c.ClearFocus(); m_st_open = false; return; }
	// Save. An unchanged text is no model call (a file with mixed line ends is never rewritten).
	if (m_st_area.text == m_st_original) { c.ClearFocus(); m_st_open = false; return; }
	std::string out_text, utf8, error;
	for (size_t i = 0; i < m_st_area.text.size(); ++i)
	{
		if (m_st_area.text[i] == '\n') out_text += m_st_eol;
		else out_text += m_st_area.text[i];
	}
	Cp1251ToUtf8(out_text, utf8);
	if (m_model->ReplaceScriptText(utf8, &error))
	{
		c.ClearFocus();
		m_st_open = false;
		m_view.selected_nodes.clear();
		PanelToast(f, "Script text applied", 1);
		return;
	}
	Utf8ToCp1251(error.empty() ? std::string("refused") : error, m_st_failure);
	m_st_failed = true;
	PanelToast(f, "Not applied: " + (error.empty() ? std::string("refused") : error), 3);
}

// ---------------------------------------------------------------------------------------------
// The timeline, drops and armed clicks
// ---------------------------------------------------------------------------------------------
void CEditorShell::SelectRow(SFrameContext& f, int node, bool seek)
{
	(void)f;
	const int i = RowIndexOf(node);
	if (i < 0) return;
	if (m_ctx.Input().shift || m_click_shift)
	{
		if (std::find(m_view.selected_nodes.begin(), m_view.selected_nodes.end(), node) == m_view.selected_nodes.end()) m_view.selected_nodes.push_back(node);
	}
	else m_view.selected_nodes.assign(1, node);
	if (seek && m_rows[i].tick >= 0) m_model->Seek((unsigned)m_rows[i].tick);
}

void CEditorShell::PlaceOnNode(SFrameContext& f, int element, int node)
{
	const int row = ApplyElementOnNode(f, element, node);
	BuildNodeViews(*m_model, m_rows);
	// The new row, or the row the element went to when it adds none: the inspector shows it, and opens
	// the text field of an item whose token the user writes (no placeholder is left unseen).
	if (row >= 0) m_view.selected_nodes.assign(1, row);
	else if (row == -1 && RowIndexOf(node) >= 0) m_view.selected_nodes.assign(1, node);
}

void CEditorShell::PlaceAtTick(SFrameContext& f, int element, int tick)
{
	IEditorModel& m = *m_model;
	// The one insertion at a tick (PlaceAtTickEdits), as a drop on the trail places.
	STickPlace place;
	if (!PlaceAtTickEdits(m, m_view, element, tick, place))
	{
		if (place.pending) PanelToast(f, place.stopped ? kPlaceStoppedText : kPlacePendingText, 0);
		else if (place.refused) PanelToast(f, place.refused, 2);          // it would move what follows: nothing is written
		return;
	}
	const int row = ApplyElementEdits(f, place.edits);
	if (row != -2 && place.into_jump) PanelToast(f, kPlaceIntoJumpText, 0);
	BuildNodeViews(m, m_rows);
	if (row >= 0) m_view.selected_nodes.assign(1, row);
}

void CEditorShell::Drops(SFrameContext& f, int outline_clicked)
{
	const ui::SInput& in = m_ctx.Input();
	const int armed = m_view.armed_element;
	// A click on an outline row: an armed tile lands there (X5), else the row is selected and the playhead goes to it.
	if (outline_clicked >= 0)
	{
		if (armed >= 0 && armed != eElRuler)
		{
			PlaceOnNode(f, armed, outline_clicked);
			if (!(m_view.armed_sticky || in.shift || m_click_shift)) { m_view.armed_element = -1; m_view.armed_sticky = false; }
		}
		else SelectRow(f, outline_clicked, true);
	}
	// A palette tile released over the outline (on a row) or the timeline (at the pointer's tick).
	if (m_drag.active && in.released[0] && in.mouse_valid)
	{
		if (ui::Contains(m_rects.outline, in.mouse_x, in.mouse_y) && m_view.hot_node >= 0)
		{
			if (m_drag.element_id == eElRuler) PanelToast(f, kRulerPlaceText, 0);     // view state, not an edit of a row
			else PlaceOnNode(f, m_drag.element_id, m_view.hot_node);
		}
		else if (ui::Contains(m_rects.timeline, in.mouse_x, in.mouse_y) && m_model->SampleCount())
		{
			const STimelineMap map = TimelineMapOf(m_rects.timeline, m_ctx.Scale(), m_view);
			float t = floorf(XToTick(map, in.mouse_x) + 0.5f);
			if (t < 0) t = 0;
			PlaceAtTick(f, m_drag.element_id, (int)t);
		}
	}
}

void CEditorShell::Timeline(SFrameContext& f, const STimelineResult& t)
{
	using namespace shell_detail;
	IEditorModel& m = *m_model;
	const int armed = m_view.armed_element;
	if (t.hover_tick >= 0) { m_hover_tick = t.hover_tick; m_hover_place_tick = t.place_tick; }
	if (t.pip_clicked >= 0)
	{
		if (armed >= 0 && armed != eElRuler)
		{
			PlaceOnNode(f, armed, t.pip_clicked);
			if (!(m_view.armed_sticky || m_ctx.Input().shift || m_click_shift)) { m_view.armed_element = -1; m_view.armed_sticky = false; }
		}
		else SelectRow(f, t.pip_clicked, true);
	}
	if (t.seek)
	{
		if (armed >= 0 && armed != eElRuler)
		{
			PlaceAtTick(f, armed, t.seek_place_tick >= 0 ? t.seek_place_tick : (int)t.seek_tick);
			if (!(m_view.armed_sticky || m_ctx.Input().shift || m_click_shift)) { m_view.armed_element = -1; m_view.armed_sticky = false; }
		}
		else m.Seek(t.seek_tick);
	}
	// Scrubbing moves only the ghost; the seek comes with the release (X11).
	m_scrubbing = t.scrubbing;
	if (t.scrubbing && t.scrub_tick < m.SampleCount() && m_view.camera != eCameraFirstPerson)
	{
		m_scrub_tick = t.scrub_tick;
		world_detail::Capsule(m_3d, world_detail::SCam(m_frame, m_ctx.Scale()), m.Sample(t.scrub_tick), ui::kText);
	}
	// A timer's pip dragged: one edit group in interactive mode, the wait changed live by whole ticks.
	// The item is found again from the pip's node every frame; when it is no longer that timer (the
	// document changed under the drag), the drag ends there.
	if (m_pip_group)
	{
		std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
		const int item = m_pip_node >= 0 && m_pip_node < (int)nodes.size() ? nodes[m_pip_node].wait_item : -1;
		const bool timer = item >= 0 && item < (int)m.Document().items.size() && (m.Document().items[item].info.opcode == tasg::opWaitPH || m.Document().items[item].info.opcode == tasg::opWaitMS);
		if (item != m_pip_item || !timer || ((t.pip_drag || t.pip_drag_ended) && t.pip_node != m_pip_node))
		{
			m.SetInteractive(false); m.EndEditGroup();
			m_pip_group = false; m_pip_item = -1; m_pip_node = -1;
			SPanelState& ps = PanelState();
			ps.tl_pip_down = false; ps.tl_pip_moved = false;
			m_ctx.CancelPress();
			return;
		}
	}
	if ((t.pip_drag || t.pip_drag_ended) && t.pip_node >= 0 && !m.Document().read_only)
	{
		std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
		if (!m_pip_group)
		{
			const int item = t.pip_node < (int)nodes.size() ? nodes[t.pip_node].wait_item : -1;
			if (item >= 0)
			{
				m_pip_group = true; m_pip_item = item; m_pip_node = t.pip_node;
				m_pip_base = m_pip_last = m.Document().items[item].info.value;
				m.BeginEditGroup(); m.SetInteractive(true);
			}
		}
		if (m_pip_group && m_pip_item >= 0 && m_pip_item < (int)m.Document().items.size())
		{
			const SItem& it = m.Document().items[m_pip_item];
			const float per_tick = TimerTickCount(m, it.info.opcode);       // a tick of lockstep 2 is two steps of waitPH
			float value = m_pip_base + t.pip_delta_ticks * per_tick;
			if (value < per_tick) value = per_tick;
			if (value != m_pip_last && m.Apply(MakeEdit(eEditSetValue, m_pip_item, 0, 0, value, std::string(), m.AmbientStrafebot()))) m_pip_last = value;
		}
	}
	if (m_pip_group && (t.pip_drag_ended || !t.pip_drag))
	{
		m.SetInteractive(false); m.EndEditGroup();
		m_pip_group = false; m_pip_item = -1; m_pip_node = -1;
	}
	// The work end's flag: what it was at the press comes back on Esc.
	if (PanelState().tl_flag_down && !m_flag_drag) { m_flag_drag = true; m_flag_base = m.WorkEnd(); }
	if (t.work_end_changed) m.SetWorkEnd(t.work_end);
	if (!PanelState().tl_flag_down) m_flag_drag = false;
	// "Run live past this" advances the world (plan 3 Task 9): live from a reload up to the next node after
	// the horizon's item (spec W10): the first node with a wait the prediction did not resolve by the item's
	// tick; where there is none, up to the tick after the item's, where the item has run. Frozen again there.
	if (t.advance_clicked)
	{
		SStatusView s; m.Status(s);
		std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
		int next = -1;
		for (size_t k = 1; k < nodes.size() && next < 0; ++k)
		{
			if (nodes[k].wait_item < 0) continue;
			const int resolved = m.TokenTick(nodes[k].wait_item);
			if (resolved < 0 || resolved > (int)s.tick) next = (int)k;
		}
		if (next > 0) m.Advance(next, UINT_MAX); else m.Advance(-1, s.tick + 1);
	}
}

// ---------------------------------------------------------------------------------------------
// Edits of the selection
// ---------------------------------------------------------------------------------------------
void CEditorShell::DeleteSelection(SFrameContext& f)
{
	std::vector<int> doomed;
	for (size_t i = 0; i < m_view.selected_nodes.size(); ++i)
		if (m_view.selected_nodes[i] > 0 && RowIndexOf(m_view.selected_nodes[i]) >= 0) doomed.push_back(m_view.selected_nodes[i]);
	if (doomed.empty()) return;
	std::sort(doomed.begin(), doomed.end());
	std::vector<SEdit> edits;
	// A gate that goes gives its ticks to the wait that follows: nothing after it moves. While its ticks
	// are not simulated yet the removal is refused, with the toast of a placing there.
	bool stopped = false;
	if (!CostGivenBackEdits(*m_model, doomed, edits, &stopped)) { PanelToast(f, stopped ? kPlaceStoppedText : kPlacePendingText, 0); return; }
	for (size_t i = doomed.size(); i-- > 0;) edits.push_back(MakeEdit(eEditDeleteNode, doomed[i]));
	if (ApplyPanelEdits(f, edits)) m_view.selected_nodes.clear();
}

void CEditorShell::ClearScript(SFrameContext& f)
{
	std::vector<int> doomed;
	for (size_t i = 0; i < m_rows.size(); ++i) if (m_rows[i].node > 0) doomed.push_back(m_rows[i].node);
	if (doomed.empty()) return;
	std::sort(doomed.begin(), doomed.end());
	std::vector<SEdit> edits;
	for (size_t i = doomed.size(); i-- > 0;) edits.push_back(MakeEdit(eEditDeleteNode, doomed[i]));
	if (ApplyPanelEdits(f, edits)) m_view.selected_nodes.clear();
}

void CEditorShell::CopySelection(SFrameContext& f, std::vector<SRowCopy>& out)
{
	// What the user put into each selected row (a jump row's node is its airborne node), in script order.
	(void)f;
	const SDocument& doc = m_model->Document();
	std::vector<int> picked;
	for (size_t i = 0; i < m_view.selected_nodes.size(); ++i) if (m_view.selected_nodes[i] > 0 && RowIndexOf(m_view.selected_nodes[i]) >= 0) picked.push_back(m_view.selected_nodes[i]);
	if (picked.empty()) return;
	std::sort(picked.begin(), picked.end());
	out.clear();
	for (size_t p = 0; p < picked.size(); ++p)
	{
		SRowCopy c;
		if (CopyRow(doc, picked[p], c)) out.push_back(c);
	}
}

void CEditorShell::Paste(SFrameContext& f, const std::vector<SRowCopy>& clip)
{
	if (clip.empty()) return;
	IEditorModel& m = *m_model;
	const int ambient = m.AmbientStrafebot();
	SDocument scratch = m.Document();
	std::vector<SNode> nodes; BuildNodes(scratch, nodes);
	int anchor = -1;
	for (size_t i = 0; i < m_view.selected_nodes.size(); ++i) if (RowIndexOf(m_view.selected_nodes[i]) >= 0 && m_view.selected_nodes[i] > anchor) anchor = m_view.selected_nodes[i];
	if (anchor < 0) anchor = (int)nodes.size() - 1;
	std::vector<SEdit> all;
	int select = -1;
	bool lead = false;
	for (size_t c = 0; c < clip.size(); ++c)
	{
		std::vector<SEdit> edits;
		// A jump pasted right after the start in the early start takes off behind a timer of
		// kStartJumpLeadTicks, as one placed there (StartJumpEdits): a key pressed on the start tick is lost.
		if (clip[c].jump && ElementInsertedAfter(scratch, anchor) == 0)
		{
			SInfoView info; m.Info(info);
			if (info.early_start)
			{
				char text[32];
				snprintf(text, sizeof(text), "waitPH(%d)", kStartJumpLeadTicks);
				edits.push_back(MakeEdit(eEditInsertNode, 0, 0, 0, 0.f, text, ambient));
				anchor = 1; lead = true;
			}
		}
		// The pin, the ambient state and the take-off runs are derived again at the new place.
		if (clip[c].jump) edits.push_back(JumpCopyEdit(clip[c], anchor, ambient));
		else edits.push_back(MakeEdit(eEditInsertNode, anchor, 0, 0, 0.f, clip[c].wait, ambient));
		int row = -1, free_item = -1;
		if (!PlacementResult(scratch, edits, row, free_item) || row < 0) { PanelToast(f, "Cannot paste here", 3); return; }
		if (!clip[c].jump)
			for (size_t k = 0; k < clip[c].items.size(); ++k) edits.push_back(MakeEdit(eEditAddItem, row, -1, 0, 0.f, clip[c].items[k], ambient));
		for (size_t k = 0; k < edits.size(); ++k)
		{
			std::string error;
			if (!ApplyEdit(scratch, edits[k], &error)) { PanelToast(f, "Cannot paste here: " + error, 3); return; }
			all.push_back(edits[k]);
		}
		anchor = row; select = row;
	}
	if (ApplyPanelEdits(f, all) && select >= 0)
	{
		if (lead) PanelToast(f, kStartJumpLeadText, 0);
		BuildNodeViews(m, m_rows);
		m_view.selected_nodes.assign(1, select);
	}
}

void CEditorShell::NudgeYaw(SFrameContext& f, float degrees)
{
	const int r = SelectedRowIndex();
	if (r < 0) return;
	IEditorModel& m = *m_model;
	const SDocument& doc = m.Document();
	const SNodeView& v = m_rows[r];
	// The yaw the inspector's dial and step buttons of this row edit (RowYawItem): on the plain row of a
	// node a jump takes off from, the yaw added by the last press stands in front of the take-off run.
	const int yaw_item = RowYawItem(doc, v);
	std::vector<SEdit> edits;
	if (yaw_item >= 0)
	{
		const float value = SnapToStep(WrapDegrees(doc.items[yaw_item].info.value + degrees), kEditDecimals);
		edits.push_back(MakeEdit(eEditSetValue, yaw_item, 0, 0, value));
	}
	else
	{
		// No yaw of its own: one is added from the yaw in force on its tick.
		float yaw = 0;
		if (v.tick >= 0 && (size_t)v.tick < m.SampleCount()) yaw = m.Sample((size_t)v.tick).yaw * 180.f / 3.14159265f;
		char text[48];
		snprintf(text, sizeof(text), "yaw(%s)", tasg::FormatFloatShortest(SnapToStep(WrapDegrees(yaw + degrees), kEditDecimals)).c_str());
		edits.push_back(MakeEdit(eEditAddItem, v.is_jump ? v.takeoff_node : v.node, -1, 0, 0.f, text));
	}
	ApplyPanelEdits(f, edits);
}

void CEditorShell::NudgeTimer(SFrameContext& f, int ticks)
{
	const int r = SelectedRowIndex();
	if (r < 0 || m_rows[r].is_jump || m_rows[r].node <= 0) return;
	IEditorModel& m = *m_model;
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	const int w = m_rows[r].node < (int)nodes.size() ? nodes[m_rows[r].node].wait_item : -1;
	if (w < 0) return;
	const SItem& it = m.Document().items[w];
	if (it.info.opcode != tasg::opWaitMS && it.info.opcode != tasg::opWaitPH) { PanelToast(f, "Only a timer changes by ticks", 0); return; }
	const float per_tick = TimerTickCount(m, it.info.opcode);
	float value = it.info.value + ticks * per_tick;
	if (value < per_tick) value = per_tick;
	std::vector<SEdit> edits(1, MakeEdit(eEditSetValue, w, 0, 0, value));
	ApplyPanelEdits(f, edits);
}

void CEditorShell::ToggleStrafebot(SFrameContext& f)
{
	const int r = SelectedRowIndex();
	if (r < 0) return;
	const SNodeView& v = m_rows[r];
	std::vector<SEdit> edits;
	if (v.is_jump) edits.push_back(MakeEdit(eEditSetJumpStrafed, v.takeoff_node, v.strafed ? 0 : 1, v.jump_side < 0 ? 0 : v.jump_side));
	else
	{
		const SDocument& doc = m_model->Document();
		std::vector<SNode> nodes; std::vector<SNodeState> states;
		BuildNodes(doc, nodes); DeriveStates(doc, nodes, states);
		if (v.node < 0 || v.node >= (int)states.size()) return;
		int on = states[v.node].strafebot;
		if (on < 0) { const int a = m_model->AmbientStrafebot(); on = a < 0 ? 0 : (a & 1); }
		edits.push_back(MakeEdit(eEditSetStrafebot, v.node, on ? 0 : 1, -1));
	}
	ApplyPanelEdits(f, edits);
}

void CEditorShell::FocusSelection()
{
	using namespace shell_detail;
	IEditorModel& m = *m_model;
	std::vector<SVec> points;
	for (size_t i = 0; i < m_view.selected_nodes.size(); ++i)
	{
		const int r = RowIndexOf(m_view.selected_nodes[i]);
		if (r >= 0 && m_rows[r].tick >= 0 && (size_t)m_rows[r].tick < m.SampleCount()) points.push_back(V3(m.Sample((size_t)m_rows[r].tick).pos));
	}
	if (points.empty()) points.push_back(V3(m_actor));
	SVec c = { 0, 0, 0 };
	for (size_t i = 0; i < points.size(); ++i) c = Add(c, points[i]);
	c = Scale(c, 1.f / points.size());
	float radius = ui::kShellFocusPadM;
	for (size_t i = 0; i < points.size(); ++i) { const float d = Length(Sub(points[i], c)) + ui::kShellFocusPadM; if (d > radius) radius = d; }
	m_camera.Focus(c, radius);
}

// ---------------------------------------------------------------------------------------------
// Loop playback and the selection
// ---------------------------------------------------------------------------------------------
void CEditorShell::LoopPlayback()
{
	// X11: the selected node's stretch, to the landing after the next node, replayed at real time while
	// it is on; a stretch that ends at the path's end starts again when play stops there.
	const bool was_playing = m_was_playing;
	m_was_playing = m_model->Playing();
	// An edit stops play (X2: the path is simulated again); the loop goes on after it (X11: "also while
	// its values are being changed"): an edit while the loop played asks for its stretch again, which
	// the session plays once the re-simulation has ended.
	// The re-simulation may not have reached the row yet (its tick is unknown until it has): the
	// stretch is asked for again once the row has its tick.
	const unsigned revision = m_model->DocumentRevision();
	if (revision != m_loop_revision && (was_playing || m_was_playing)) m_loop_resume = true;
	m_loop_revision = revision;
	if (!m_view.loop_selection) { m_loop_resume = false; return; }
	const int r = SelectedRowIndex();
	if (r < 0 || m_rows[r].tick < 0) return;
	if (m_loop_resume)
	{
		m_loop_resume = false;
		PlayFrom((unsigned)m_rows[r].tick, 1.f);
		m_was_playing = true;
		return;
	}
	int end = -1;
	for (size_t i = r + 1; i < m_rows.size() && end < 0; ++i) if (m_rows[i].is_jump && m_rows[i].tick_landing >= 0) end = m_rows[i].tick_landing;
	if (end < 0 && (size_t)r + 1 < m_rows.size()) end = m_rows[r + 1].tick;
	if (end < 0 && m_model->SampleCount()) end = (int)m_model->SampleCount() - 1;
	if (end <= m_rows[r].tick) return;
	const int last = (int)m_model->SampleCount() - 1;
	if (m_model->Playing() ? (int)m_model->Playhead() > end : was_playing && end >= last && (int)m_model->Playhead() >= last)
	{
		PlayFrom((unsigned)m_rows[r].tick, 1.f);
		m_was_playing = true;
	}
}

void CEditorShell::KeepSelection()
{
	// A selected node that no longer has a row is dropped from the selection.
	std::vector<int>& sel = m_view.selected_nodes;
	size_t n = 0;
	for (size_t i = 0; i < sel.size(); ++i) if (RowIndexOf(sel[i]) >= 0) sel[n++] = sel[i];
	sel.resize(n);
}

void CEditorShell::UndoRedo(bool undo)
{
	// CShellModel gives back the selection of the step the document returns to.
	IEditorModel& m = *m_model;
	if (!(undo ? m.Undo() : m.Redo())) return;
	BuildNodeViews(m, m_rows);
	KeepSelection();
}

void CEditorShell::ReorderSelection(const std::vector<int>& old_nodes, int from_index, int to_index)
{
	// The rows moved as the outline shows them: the dragged row from from_index to after to_index.
	std::vector<int>& sel = m_view.selected_nodes;
	if (from_index < 0 || to_index < 0 || old_nodes.size() != m_rows.size()) { sel.clear(); return; }
	const int dest = to_index < from_index ? to_index + 1 : to_index;
	std::vector<int> moved;
	for (size_t i = 0; i < sel.size(); ++i)
	{
		const int old_index = (int)(std::find(old_nodes.begin(), old_nodes.end(), sel[i]) - old_nodes.begin());
		if (old_index >= (int)old_nodes.size()) continue;
		int index = old_index;
		if (old_index == from_index) index = dest;
		else if (from_index < to_index && old_index > from_index && old_index <= to_index) index = old_index - 1;
		else if (to_index < from_index && old_index > to_index && old_index < from_index) index = old_index + 1;
		moved.push_back(m_rows[index].node);
	}
	sel.swap(moved);
}

void CEditorShell::RevertGroup()
{
	// The document goes back to the group's begin; the cancelled step leaves nothing to redo, and the
	// selection of the step is the one the user had (CShellModel::CancelGroup).
	m_model->SetInteractive(false);
	m_history.CancelGroup();
}

void CEditorShell::CancelInProgress(EShellBusy what)
{
	SPanelState& ps = PanelState();
	SWorldState& ws = WorldState();
	switch (what)
	{
	case eShellBusyArmed: m_view.armed_element = -1; m_view.armed_sticky = false; return;
	case eShellBusyPaletteTile: m_drag.active = false; ps.pal_dragged = true; break;      // dropped nowhere
	case eShellBusyOutlineRow: ps.drag_cancelled = true; break;
	case eShellBusyScrub: ps.tl_scrub = false; m_scrubbing = false; break;               // no seek: the ghost is back at the playhead
	case eShellBusyPip:
		ps.tl_pip_down = false; ps.tl_pip_moved = false;
		if (m_pip_group) { RevertGroup(); m_pip_group = false; m_pip_item = -1; m_pip_node = -1; }
		break;
	case eShellBusyWorkEnd:
		ps.tl_flag_down = false; ps.tl_flag_moved = false;
		if (m_flag_drag) { m_model->SetWorkEnd(m_flag_base); m_flag_drag = false; }
		break;
	case eShellBusyWorld:
		if (ws.group_open) { RevertGroup(); ws.group_open = false; }
		if (ws.drag != eWorldDragNone) { ws.drag = eWorldDragClick; ws.moved = true; }     // the release is no click
		break;
	case eShellBusyInspector:
		if (ps.ins_group_open) { RevertGroup(); ps.ins_group_open = false; }
		ps.ins_chip_down = false; ps.ins_chip_moved = false;
		break;
	default: break;
	}
	m_ctx.CancelPress();
}

void CEditorShell::CancelEveryDrag(EShellBusy first)
{
	// Esc and cancel_drag give back every open drag, not only the one InProgress() names first: two
	// kinds can be busy at once (a press of another button), and a group left open would be committed
	// by its panel once the press ended.
	SPanelState& ps = PanelState();
	SWorldState& ws = WorldState();
	if (m_drag.active) CancelInProgress(eShellBusyPaletteTile);
	if (ps.drag_active && ps.drag_moved && !ps.drag_cancelled) CancelInProgress(eShellBusyOutlineRow);
	if (ps.tl_scrub) CancelInProgress(eShellBusyScrub);
	if (m_pip_group || (ps.tl_pip_down && ps.tl_pip_moved)) CancelInProgress(eShellBusyPip);
	if (ps.tl_flag_down) CancelInProgress(eShellBusyWorkEnd);
	if (ws.group_open || (ws.drag != eWorldDragNone && ws.drag != eWorldDragClick)) CancelInProgress(eShellBusyWorld);
	if (ps.ins_group_open || (ps.ins_chip_down && ps.ins_chip_moved)) CancelInProgress(eShellBusyInspector);
	CancelInProgress(first == eShellBusyArmed ? eShellBusyWidget : first);
}

void CEditorShell::CloseGroups(bool inspector_ran, bool world_ran)
{
	// A drag whose panel stopped running (hidden, or first person) ends here, its edits kept.
	IEditorModel& m = *m_model;
	SPanelState& ps = PanelState();
	SWorldState& ws = WorldState();
	if (ps.ins_group_open && !inspector_ran)
	{
		m.EndEditGroup(); m.SetInteractive(false);
		ps.ins_group_open = false; ps.ins_chip_down = false;
		m_ctx.CancelPress();
	}
	if (!world_ran && (ws.group_open || ws.drag != eWorldDragNone))
	{
		if (ws.group_open) { m.EndEditGroup(); m.SetInteractive(false); ws.group_open = false; }
		ws.drag = eWorldDragNone;
	}
}

void CEditorShell::EndAllDrags()
{
	IEditorModel& m = *m_model;
	SPanelState& ps = PanelState();
	SWorldState& ws = WorldState();
	if (ps.ins_group_open) { m.EndEditGroup(); m.SetInteractive(false); ps.ins_group_open = false; }
	if (ws.group_open) { m.EndEditGroup(); m.SetInteractive(false); ws.group_open = false; }
	if (m_pip_group) { m.SetInteractive(false); m.EndEditGroup(); m_pip_group = false; }
	m_flag_drag = false;
	m_drag.active = false;
}

}
