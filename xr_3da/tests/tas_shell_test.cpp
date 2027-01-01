// Standalone unit test of the TAS editor's shell (ui/TasEdShell.h, not part of any vcxproj): key
// actions and typing, transport, selection, delete and undo, the clipboard of nodes, armed tiles and
// drops, the empty script, and the ideal session of the brief, on the fake model, the fake font
// atlas and the flat world, with scripted SShellInput frames (tas_shell_driver.h). Build:
//   build_test.bat tas_shell_test      (writes intermediate\tas_tests_bin\tas_shell_test.exe)
// The last line of a passing run is "all ok". The key table's own tests (keys_roundtrip_and_defaults,
// binding_moves_key_inside_group, ctrl_actions_need_ctrl) are in tas_core_math_test.cpp.
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <algorithm>
#include "../TASScriptGrammar.h"
#include "core/TasEdGeometry.inl"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdTimelineMath.inl"
#include "core/TasEdElements.inl"
#include "core/TasEdCamera.inl"
#include "core/TasEdKeys.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasEdLayout.inl"
#include "ui/TasEdTopBar.inl"
#include "ui/TasEdOutline.inl"
#include "ui/TasEdMenu.inl"
#include "core/TasEdProjectile.inl"
#include "ui/TasEdTimeline.inl"
#include "ui/TasEdInspector.inl"
#include "ui/TasEdPalette.inl"
#include "ui/TasEdWorldDraw.inl"
#include "ui/TasEdWorldLayer.inl"
#include "ui/TasEdGizmo.inl"
#include "core/TasEdStats.inl"
#include "ui/TasEdStatsPanel.inl"
#include "ui/TasEdShell.inl"

#include "tas_fake_model.h"
#include "tas_test_util.h"
#include "tas_shell_driver.h"

using namespace tased;
using namespace tased::ui;
using namespace tas_test;
using namespace tas_shell;

static SAtlas g_atlas;

static std::string Text(const CFakeModel& m) { return WriteScript(m.Document()); }

static std::vector<std::string> Lines(const std::string& text)
{
	std::vector<std::string> out;
	size_t from = 0;
	while (from <= text.size())
	{
		size_t at = text.find('\n', from);
		if (at == std::string::npos) at = text.size();
		std::string line = text.substr(from, at - from);
		if (!line.empty() && line[line.size() - 1] == '\r') line.erase(line.size() - 1);
		out.push_back(line);
		from = at + 1;
	}
	return out;
}

// Whether a row with that title and detail exists.
static bool HasRow(const SDriver& d, const char* title, const char* detail_part) { return d.RowNodeWith(title, detail_part) >= 0; }

// The gate of the demo that turns to yaw -35, selected.
static int SelectGate35(SDriver& d)
{
	d.Idle(2);
	const int node = d.RowNodeWith("Gate", "-35");
	d.shell.View().selected_nodes.assign(1, node);
	d.Idle(2);
	return node;
}

// The pip of a row on the timeline (the view scrolled so that it is inside).
static void PipOf(SDriver& d, int node, float& x, float& y)
{
	const SNodeView* row = d.Row(node);
	SViewState& v = d.shell.View();
	v.timeline_first_tick = row->tick > 300 ? (float)(row->tick - 300) : 0.f;
	d.Idle(2);
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, v);
	x = floorf(TickToX(map, (float)row->tick) + 0.5f);
	y = r.y0 + kTimelinePipY;
}

// ---------------------------------------------------------------------------------------------
// Keys and typing
// ---------------------------------------------------------------------------------------------
static void bound_keys_do_not_fire_while_typing()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(80);
	d.Key("k1");                                                         // free camera: W would fly
	CHECK(d.shell.View().camera == eCameraFree);
	const int gate = SelectGate35(d);
	CHECK(gate > 0);
	const SRect label = PanelState().ins_label;
	CHECK(Width(label) > 0);
	d.Click(label);
	const SCameraPose before = d.shell.Camera().Pose();
	for (int i = 0; i < 10; ++i)
	{
		SShellInput in = d.Input(d.mx, d.my);
		in.keys_held[0] = "kW"; in.keys_held_count = 1;
		if (i == 0) { in.keys_pressed[0] = "kW"; in.keys_pressed_count = 1; strcpy(in.ui.text, "W"); }
		d.Frame(in);
	}
	const SCameraPose after = d.shell.Camera().Pose();
	CHECK(close_to(before.position.x, after.position.x) && close_to(before.position.y, after.position.y) && close_to(before.position.z, after.position.z));
	CHECK(d.shell.Context().KeysTaken());
	d.Escape();                                                          // leaves the field
	CHECK(!d.shell.View().menu_open);
	CHECK(!d.shell.Context().KeysTaken());
	CHECK(model.Document().items.size() > 0 && Text(model).find("label=") == std::string::npos);      // Esc cancelled the typed W
	d.Escape();                                                          // now the menu
	CHECK(d.shell.View().menu_open);
	d.Escape();                                                          // and closes it again
	CHECK(!d.shell.View().menu_open);
	// The fly key moves the free camera when no field has the keys.
	const SCameraPose p0 = d.shell.Camera().Pose();
	for (int i = 0; i < 10; ++i) { SShellInput in = d.Input(d.mx, d.my); in.keys_held[0] = "kW"; in.keys_held_count = 1; d.Frame(in); }
	const SCameraPose p1 = d.shell.Camera().Pose();
	CHECK(fabsf(p1.position.x - p0.position.x) + fabsf(p1.position.z - p0.position.z) > 0.5f);
}

static void esc_disarms_before_the_menu()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	d.shell.View().armed_element = eElGate;
	d.Escape();
	CHECK(d.shell.View().armed_element == -1);
	CHECK(!d.shell.View().menu_open);
	d.Escape();
	CHECK(d.shell.View().menu_open);
}

// The receiver opens the console with its key and never records it (G2-M17, fix round 1 of Task 20 of
// plan 2): a console key that reached the shell anyway does nothing (no action can be bound to it).
static void console_key_does_nothing_in_the_shell()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const std::string text = Text(model);
	const ECameraMode camera = d.shell.View().camera;
	SShellInput in = d.Input(d.mx, d.my);
	in.keys_pressed[0] = "kGRAVE"; in.keys_pressed_count = 1;
	d.Frame(in);
	d.Idle(1);
	CHECK(Text(model) == text && d.shell.View().camera == camera && !d.shell.View().menu_open && !model.Playing());
}

// ---------------------------------------------------------------------------------------------
// Transport
// ---------------------------------------------------------------------------------------------
static void space_toggles_play()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.Seek(123);
	d.Key("kSPACE");
	CHECK(model.Playing());
	CHECK(d.shell.View().play_started_at == 123);
	d.Key("kSPACE");
	CHECK(!model.Playing());
}

// A live run takes frames (the fake model's session timing): play or pause ends it and the playhead
// is back where it started; a seek, a step, a second live run or a verification asked during it are
// dropped, never carried out after it; the prediction's chip says LIVE RUN while it runs.
static void a_live_run_ends_on_play_or_pause_and_keeps_no_request()
{
	CFakeModel model;
	model.SetSessionTiming(true);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.Seek(150);
	d.Idle(1);
	CHECK(model.Playhead() == 150);
	d.Key("kF5");
	CHECK(model.LiveRunning());
	float x, y;
	CHECK(d.TextAt("LIVE RUN", d.shell.Rects().top_bar, x, y));
	d.Key("kEND"); d.Key("kRIGHT"); d.Key("kF5"); d.Key("kF6");
	CHECK(model.LiveRunning() && model.Playhead() == 150);
	d.Key("kSPACE");
	CHECK(!model.LiveRunning() && !model.Playing() && model.Playhead() == 150);
	d.Idle(CFakeModel::kFakeLiveFrames + 5);
	CHECK(!model.LiveRunning() && !model.Playing() && model.Playhead() == 150);
	CHECK(!d.TextAt("LIVE RUN", d.shell.Rects().top_bar, x, y));
	// The stop key ends one as well; a run that ends by itself returns there too.
	d.Key("kF5"); CHECK(model.LiveRunning());
	d.Key("kBACK"); CHECK(!model.LiveRunning() && model.Playhead() == 150);
	d.Key("kF5"); d.Idle(CFakeModel::kFakeLiveFrames + 2);
	CHECK(!model.LiveRunning() && !model.Playing() && model.Playhead() == 150);
}

// Fix round 2 (S5-01, S5-25, M9), on the fake model's session timing (play, pause and a seek are
// requests of the next frame; an edit stops play): the speed chip sets the pace and starts nothing,
// also at the path's end; loop playback goes on after an edit; Stop after "play from selection"
// returns to the selection's tick.
static void make_dirty(CFakeModel& model);

static void speed_chip_sets_the_pace_and_starts_nothing()
{
	CFakeModel model;
	model.SetSessionTiming(true);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	float x, y;
	CHECK(d.TextAt("1x", d.shell.Rects().top_bar, x, y));
	d.Click(x, y);
	d.Idle(2);
	CHECK(!model.Playing() && model.PlaySpeed() == 2.f);
	model.Seek((unsigned)model.SampleCount() - 1);
	d.Idle(2);
	CHECK(d.TextAt("2x", d.shell.Rects().top_bar, x, y));
	d.Click(x, y);
	d.Idle(2);
	CHECK(!model.Playing() && model.PlaySpeed() == 4.f);                // at the path's end too
	d.Key("kHOME");
	d.Key("kSPACE");
	d.Idle(1);
	CHECK(model.Playing() && model.PlaySpeed() == 4.f);                 // the next play runs at it
}

static void loop_goes_on_after_an_edit()
{
	CFakeModel model;
	model.SetSessionTiming(true);
	SDriver d(&model, &g_atlas);
	const int gate = SelectGate35(d);
	const SNodeView row = *d.Row(gate);
	d.Key("kL");
	d.Idle(1);
	CHECK(d.shell.View().loop_selection && model.Playing());
	model.AdvancePlay(5);
	make_dirty(model);                                                   // an edit from outside the shell: play stops
	CHECK(!model.Playing());
	d.Idle(3);
	CHECK(model.Playing() && (int)model.Playhead() == row.tick);
	d.Key("kL");
	CHECK(!d.shell.View().loop_selection);
}

static void stop_after_play_from_selection_returns_to_its_tick()
{
	CFakeModel model;
	model.SetSessionTiming(true);
	SDriver d(&model, &g_atlas);
	const int gate = SelectGate35(d);
	const int tick = d.Row(gate)->tick;
	model.Seek(5);
	d.Idle(2);
	d.Key("kRETURN");
	CHECK(d.shell.View().play_started_at == (unsigned)tick);
	d.Idle(1);
	CHECK(model.Playing());
	model.AdvancePlay(20);
	d.Key("kBACK");
	d.Idle(2);
	CHECK(!model.Playing() && (int)model.Playhead() == tick);
}

static void arrows_step()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.Seek(100);
	d.Key("kRIGHT"); CHECK(model.Playhead() == 101);
	d.Key("kLEFT"); CHECK(model.Playhead() == 100);
	d.Key("kUP"); CHECK(model.Playhead() == 110);
	d.Key("kDOWN"); CHECK(model.Playhead() == 100);
	int next = INT_MAX;
	for (size_t i = 0; i < d.shell.Rows().size(); ++i) { const int t = d.shell.Rows()[i].tick; if (t > 100 && t < next) next = t; }
	d.Key("kNEXT"); CHECK((int)model.Playhead() == next);
	d.Key("kPRIOR"); CHECK(model.Playhead() == 0);
	d.Key("kEND"); CHECK(model.Playhead() == model.SampleCount() - 1);
	d.Key("kHOME"); CHECK(model.Playhead() == 0);
}

static void stop_returns_to_play_start()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.Seek(200);
	d.Key("kSPACE");
	model.Seek(300); model.Play(1);                                      // the play went on
	d.Idle(2);
	d.Key("kBACK");
	CHECK(model.Playhead() == 200);
	CHECK(!model.Playing());
}

static void loop_restarts_at_selection()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	const int gate = SelectGate35(d);
	const int index = d.RowIndex(gate);
	const SNodeView row = d.shell.Rows()[index];
	int end = -1;
	for (size_t i = index + 1; i < d.shell.Rows().size() && end < 0; ++i) if (d.shell.Rows()[i].is_jump && d.shell.Rows()[i].tick_landing >= 0) end = d.shell.Rows()[i].tick_landing;
	CHECK(end > row.tick);
	d.Key("kL");
	CHECK(d.shell.View().loop_selection);
	CHECK((int)model.Playhead() == row.tick && model.Playing());
	model.Seek((unsigned)end - 3); model.Play(1);
	d.Idle(1);
	CHECK((int)model.Playhead() == end - 3);                             // before the landing: plays on
	model.Seek((unsigned)end + 2); model.Play(1);
	d.Idle(1);
	CHECK((int)model.Playhead() == row.tick);
	CHECK(model.Playing());
	d.Key("kL");
	CHECK(!d.shell.View().loop_selection);
	// Play from selection.
	model.Seek(5);
	d.Key("kRETURN");
	CHECK((int)model.Playhead() == row.tick && model.Playing());
	CHECK((int)d.shell.View().play_started_at == row.tick);
}

// ---------------------------------------------------------------------------------------------
// Selection, delete, undo
// ---------------------------------------------------------------------------------------------
static void delete_removes_selected_node_and_clears_selection()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	SelectGate35(d);
	const size_t rows = d.shell.Rows().size();
	d.Key("kDELETE");
	CHECK(d.shell.Rows().size() == rows - 1);
	CHECK(!HasRow(d, "Gate", "-35"));
	CHECK(d.shell.View().selected_nodes.empty());
	CHECK(Text(model).find("yaw(-35)") == std::string::npos);
	// The start row cannot be deleted.
	d.shell.View().selected_nodes.assign(1, 0);
	const std::string text = Text(model);
	d.Key("kDELETE");
	CHECK(Text(model) == text);
}

static void drag_the_timer_pip(SDriver& d, int node, float dx)
{
	float x, y;
	PipOf(d, node, x, y);
	d.Drag(x, y, x + dx, y, 10);
}

static void undo_after_drag_restores_everything()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const int timer = d.RowNodeWith("Timer 100 steps");
	CHECK(timer > 0);
	const std::string text = Text(model);
	const unsigned hash = d.PathHash();
	const size_t samples = model.SampleCount();
	drag_the_timer_pip(d, timer, 60);
	CHECK(Text(model) != text);
	CHECK(d.PathHash() != hash);
	d.Key("kZ", true);
	CHECK(Text(model) == text);
	CHECK(d.PathHash() == hash && model.SampleCount() == samples);
	CHECK(HasRow(d, "Timer 100 steps", ""));
	d.Key("kY", true);                                                   // redo brings the drag back
	CHECK(Text(model) != text);
}

static void drag_is_one_undo_step()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const int timer = d.RowNodeWith("Timer 100 steps");
	const std::string text = Text(model);
	model.applied.clear();
	drag_the_timer_pip(d, timer, 60);
	size_t values = 0;
	for (size_t i = 0; i < model.applied.size(); ++i) if (model.applied[i].kind == eEditSetValue) ++values;
	CHECK(values >= 2);                                                  // the path followed the drag
	CHECK(model.CanUndo());
	model.Undo();
	CHECK(Text(model) == text);
	CHECK(!model.CanUndo());                                             // the history was empty before: one step
}

class CCountingModel : public CFakeModel {
public:
	int interactive_on, interactive_off, groups_begun, groups_ended;
	CCountingModel() : interactive_on(0), interactive_off(0), groups_begun(0), groups_ended(0) {}
	virtual void SetInteractive(bool on) { CFakeModel::SetInteractive(on); if (on) ++interactive_on; else ++interactive_off; }
	virtual void BeginEditGroup() { CFakeModel::BeginEditGroup(); ++groups_begun; }
	virtual void EndEditGroup() { CFakeModel::EndEditGroup(); ++groups_ended; }
	virtual void CancelGroup() { CFakeModel::CancelGroup(); ++groups_ended; }
};

static void drag_sets_interactive_mode_once()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const int timer = d.RowNodeWith("Timer 100 steps");
	float x, y;
	PipOf(d, timer, x, y);
	const int on0 = model.interactive_on, off0 = model.interactive_off, b0 = model.groups_begun, e0 = model.groups_ended;
	// Press and move, still held: interactive and inside a group.
	d.Frame(d.Input(x, y));
	{ SShellInput in = d.Input(x, y); in.ui.down[0] = in.ui.pressed[0] = true; d.Frame(in); }
	for (int k = 1; k <= 8; ++k) { SShellInput in = d.Input(x + k * 6.f, y); in.ui.down[0] = true; d.Frame(in); }
	CHECK(model.Interactive());
	CHECK(model.interactive_on - on0 == 1 && model.groups_begun - b0 == 1);
	CHECK(model.interactive_off == off0 && model.groups_ended == e0);
	{ SShellInput in = d.Input(x + 48.f, y); in.ui.released[0] = true; d.Frame(in); }
	d.Idle(2);
	CHECK(!model.Interactive());
	CHECK(model.interactive_on - on0 == 1 && model.interactive_off - off0 == 1);
	CHECK(model.groups_begun - b0 == 1 && model.groups_ended - e0 == 1);
}

static void select_all_and_clear_keep_start()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const std::string text = Text(model);
	const size_t rows = d.shell.Rows().size();
	d.Key("kA", true);
	CHECK(d.shell.View().selected_nodes.size() == rows - 1);
	CHECK(std::find(d.shell.View().selected_nodes.begin(), d.shell.View().selected_nodes.end(), 0) == d.shell.View().selected_nodes.end());
	d.Escape();
	CHECK(d.shell.View().menu_open);
	float x, y;
	CHECK(d.TextAt("Clear script (keep start)", MakeRect(0, 0, d.w, d.h), x, y, true));
	d.Click(x, y);
	CHECK(d.shell.Rows().size() == 1);
	CHECK(Text(model).find("yaw(-44)") != std::string::npos);            // the start keeps its items
	d.Key("kZ", true);
	CHECK(Text(model) == text);                                          // one edit group
	CHECK(d.shell.Rows().size() == rows);
}

// ---------------------------------------------------------------------------------------------
// Clipboard and editing keys
// ---------------------------------------------------------------------------------------------
static int CountOf(const std::string& text, const std::string& what)
{
	int n = 0;
	for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
	return n;
}

static void copy_paste_duplicates_node_after_selection()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	const int gate = SelectGate35(d);
	const size_t rows = d.shell.Rows().size();
	const std::string text = Text(model);
	d.Key("kC", true);
	CHECK(Text(model) == text);                                          // copying changes nothing
	d.Key("kV", true);
	CHECK(d.shell.Rows().size() == rows + 1);
	CHECK(CountOf(Text(model), "yaw(-35)") == 2);
	CHECK(d.shell.View().selected_nodes.size() == 1);
	const int pasted = d.shell.View().selected_nodes.empty() ? -1 : d.shell.View().selected_nodes[0];
	CHECK(d.RowIndex(pasted) == d.RowIndex(gate) + 1);                   // right after the selection
	const SNodeView* row = d.Row(pasted);
	CHECK(row && row->title == "Gate" && row->detail.find("-35") != std::string::npos);
	// Duplicate: once more, after the pasted one, without the clipboard.
	d.Key("kD", true);
	CHECK(d.shell.Rows().size() == rows + 2);
	CHECK(CountOf(Text(model), "yaw(-35)") == 3);
	// A jump row copies as a jump.
	int jump = -1;
	for (size_t i = 0; i < d.shell.Rows().size() && jump < 0; ++i) if (d.shell.Rows()[i].is_jump && d.shell.Rows()[i].strafed) jump = d.shell.Rows()[i].node;
	d.shell.View().selected_nodes.assign(1, jump);
	d.Idle(1);
	const int jumps = CountOf(Text(model), "airborne()");
	d.Key("kD", true);
	CHECK(CountOf(Text(model), "airborne()") == jumps + 1);
	const SNodeView* copy = d.shell.View().selected_nodes.empty() ? 0 : d.Row(d.shell.View().selected_nodes[0]);
	CHECK(copy && copy->is_jump && copy->strafed);
}

static void insert_gate_key_uses_hovered_tick()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
	const float x = TickToX(map, 250.f);
	d.MoveTo(x, r.y0 + 70);
	const int hovered = (int)floorf(XToTick(map, x) + 0.5f);
	const size_t rows = d.shell.Rows().size();
	d.Key("kY");                                                         // a timer at the hovered tick
	CHECK(d.shell.Rows().size() == rows + 1);
	const SNodeView* timer = d.shell.View().selected_nodes.empty() ? 0 : d.Row(d.shell.View().selected_nodes[0]);
	CHECK(timer && timer->title.find("Timer") == 0 && timer->tick == hovered);
	d.MoveTo(TickToX(map, 300.f), r.y0 + 70);
	const int hovered2 = (int)floorf(XToTick(map, TickToX(map, 300.f)) + 0.5f);
	d.Key("kT");                                                         // a gate at the hovered tick
	CHECK(d.shell.Rows().size() == rows + 2);
	const SNodeView* gate = d.shell.View().selected_nodes.empty() ? 0 : d.Row(d.shell.View().selected_nodes[0]);
	// Its centre stands on the hovered sample: the actor enters its near face a few ticks before.
	CHECK(gate && gate->title == "Gate" && gate->reached && abs(gate->tick - hovered2) <= 5);
	// Nothing hovered: nothing inserted.
	d.MoveTo(d.w * 0.5f, 20);
	d.Key("kT");
	CHECK(d.shell.Rows().size() == rows + 2);
}

// Fix round 2 (M8): beyond the part of the path the current text has simulated (a re-simulation
// under way) a drop is refused with a toast: the nodes' ticks there are not known yet.
static void a_drop_beyond_the_simulated_part_is_refused()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.simulated_to = 200;
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
	const size_t rows = d.shell.Rows().size();
	const std::string text = Text(model);
	d.MoveTo(TickToX(map, 300.f), r.y0 + 70);
	d.Key("kT");
	CHECK(d.shell.Rows().size() == rows && Text(model) == text);
	// The refusal toast of the one placement rule (PlaceAtTickEdits) since the join with lane A's fix
	// round 2 of Task 16: kPlacePendingText while a run goes on, kPlaceStoppedText when nothing simulates
	// (this fake model is not SIMULATING).
	bool told = false;
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i)
		told = told || PanelState().toast_texts[i] == kPlacePendingText || PanelState().toast_texts[i] == kPlaceStoppedText;
	CHECK(told);
	// Inside the simulated part, on a tick before the first jump (tick 150 lies in a jump's air, where the
	// gate is written into the jump and the jump's row becomes its single items: rule X17 of lane A).
	d.MoveTo(TickToX(map, 60.f), r.y0 + 70);
	d.Key("kT");                                                         // inside the simulated part: placed
	CHECK(d.shell.Rows().size() == rows + 1 && Text(model) != text);
}

// A path cut at the front that still grows (a re-simulation): the samples are `count`, the nodes' ticks
// hold up to `front`; a wait that resolved at or after the front reads -1 (as CFrontModel of the world test).
struct CCutModel : public CFakeModel {
	size_t front, count; bool simulating;
	CCutModel() : front(0), count(0), simulating(true) {}
	virtual size_t SampleCount() const { return count < CFakeModel::SampleCount() ? count : CFakeModel::SampleCount(); }
	virtual size_t SimulatedTo() const { return front; }
	virtual int TokenTick(int item) const { const int t = CFakeModel::TokenTick(item); return t >= (int)front ? -1 : t; }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); if (simulating) out.status = eStatusSimulating; }
};

static bool Told(const char* part)
{
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i)
		if (PanelState().toast_texts[i].find(part) != std::string::npos) return true;
	return false;
}

// Fix round 2 of Task 16: an armed tile clicked on the timeline, and T and Y, past the end of a path that
// still grows are refused with the toast, as the palette drop is: they are not clamped to the last
// sample (which would put the element at the front).
static void placing_past_the_front_is_refused_in_every_way()
{
	CCutModel model; model.front = model.count = 100;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	d.shell.View().timeline_ticks_visible = 800;
	d.Idle(2);
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
	const float x = floorf(TickToX(map, 400.f));
	CHECK(XToTick(map, x) > 200.f && x < r.x1);       // before the first jump takes off: no jump straddles the front
	const std::string text = Text(model);
	const size_t rows = d.shell.Rows().size();
	const char* const keys[2] = { "kY", "kT" };
	for (int k = 0; k < 2; ++k)
	{
		d.MoveTo(x, r.y0 + 70);
		PanelState().toast_texts.clear();
		d.Key(keys[k]);
		CHECK(Text(model) == text && d.shell.Rows().size() == rows && Told("still being simulated"));
	}
	const int armed[2] = { eElGate, eElTimerSteps };
	for (int k = 0; k < 2; ++k)
	{
		d.shell.View().armed_element = armed[k];
		d.Idle(1);
		PanelState().toast_texts.clear();
		d.Click(x, r.y0 + 70);
		CHECK(Text(model) == text && d.shell.Rows().size() == rows && Told("still being simulated"));
		d.shell.View().armed_element = -1;
	}
	// A tick the run has reached is placed as before.
	d.MoveTo(floorf(TickToX(map, 60.f)), r.y0 + 70);
	d.Key("kY");
	CHECK(d.shell.Rows().size() == rows + 1);
}

// Fix round 3 of Task 16: Delete of a gate that a placing made inside a timer wait (the wait that
// follows gave up the gate's ticks) gives the ticks back: the text is the one before the placing, and
// every node after it has its old tick.
static void delete_of_a_split_gate_gives_the_ticks_back()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(50)\r\nwaitPH(40)\r\nwaitMS(300)\r\nwaitPH(20)\r\n";
	const int ticks_at[3] = { 63, 100, 135 };            // inside waitPH(40), then inside waitMS(300)
	for (int k = 0; k < 3; ++k)
	{
		CFakeModel model(text);
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		std::vector<int> before;
		{ std::vector<SNode> n; BuildNodes(model.Document(), n); for (size_t i = 1; i < n.size(); ++i) before.push_back(model.TokenTick(n[i].wait_item)); }
		STickPlace q;
		CHECK(PlaceAtTickEdits(model, d.shell.View(), eElGate, ticks_at[k], q) && q.gate);
		for (size_t i = 0; i < q.edits.size(); ++i) CHECK(model.Apply(q.edits[i]));
		d.Idle(1);
		CHECK(Text(model) != text);
		d.shell.View().selected_nodes.assign(1, q.select_node);
		d.Idle(1);
		d.Key("kDELETE");
		CHECK(Text(model) == text);
		std::vector<int> after;
		{ std::vector<SNode> n; BuildNodes(model.Document(), n); for (size_t i = 1; i < n.size(); ++i) after.push_back(model.TokenTick(n[i].wait_item)); }
		CHECK(after == before);
		CHECK(model.Undo() && Text(model) != text);          // one undo step brings the gate and the shortened wait back
	}
}

// Task 18 of plan 2: Delete of a placed gate before the re-simulation its placing started has passed
// it (its tick reads -1) is refused with the placing's toast, and nothing changes; once the run has
// passed it, Delete gives its ticks back.
struct CUnfinishedModel : public CFakeModel {
	size_t front;
	explicit CUnfinishedModel(const std::string& text) : CFakeModel(text), front((size_t)-1) {}
	virtual size_t SimulatedTo() const { return front < CFakeModel::SampleCount() ? front : CFakeModel::SampleCount(); }
	virtual int TokenTick(int item) const { const int t = CFakeModel::TokenTick(item); return t >= (int)SimulatedTo() ? -1 : t; }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); if (front < CFakeModel::SampleCount()) out.status = eStatusSimulating; }
};

static void delete_of_a_gate_waits_for_its_ticks()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(50)\r\nwaitPH(40)\r\nwaitMS(300)\r\nwaitPH(20)\r\n";
	CUnfinishedModel model(text);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	STickPlace q;
	CHECK(PlaceAtTickEdits(model, d.shell.View(), eElGate, 63, q) && q.gate);
	for (size_t i = 0; i < q.edits.size(); ++i) CHECK(model.Apply(q.edits[i]));
	std::vector<SNode> n; BuildNodes(model.Document(), n);
	const int gate_tick = model.TokenTick(n[q.select_node].wait_item);
	CHECK(gate_tick > 0);
	const std::string placed = Text(model);
	model.front = (size_t)gate_tick;                     // the run has not passed the gate
	d.shell.View().selected_nodes.assign(1, q.select_node);
	PanelState().toast_texts.clear();
	d.Idle(1);
	d.Key("kDELETE");
	CHECK(Text(model) == placed);
	bool told = false;
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) told = told || PanelState().toast_texts[i] == kPlacePendingText;
	CHECK(told);
	model.front = (size_t)-1;                            // the run has passed it
	d.Idle(1);
	d.shell.View().selected_nodes.assign(1, q.select_node);
	d.Key("kDELETE");
	CHECK(Text(model) == text);
}

// Task 18 of plan 2, fix round 1 (E-M10): while a text waits for its run (the session's SimulatedTo()
// is 0) TokenTick answers the ticks of the text before, so nothing reads -1; the gift would be counted
// from those ticks. The fake answers its full ticks with SimulatedTo() 0: Delete and the move of the
// gate's row in the outline are refused with the placing's toast, and nothing changes; with the run
// done both go through.
struct CTextWaitsModel : public CFakeModel {
	bool waits;
	explicit CTextWaitsModel(const std::string& text) : CFakeModel(text), waits(false) {}
	virtual size_t SimulatedTo() const { return waits ? 0 : CFakeModel::SimulatedTo(); }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); if (waits) out.status = eStatusSimulating; }
};

static bool ToldPending()
{
	bool told = false;
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) told = told || PanelState().toast_texts[i] == kPlacePendingText;
	return told;
}

static void removal_of_a_gate_waits_while_a_text_waits()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(50)\r\nwaitPH(40)\r\nwaitMS(300)\r\nwaitPH(20)\r\n";
	CTextWaitsModel model(text);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	STickPlace q;
	CHECK(PlaceAtTickEdits(model, d.shell.View(), eElGate, 63, q) && q.gate);
	for (size_t i = 0; i < q.edits.size(); ++i) CHECK(model.Apply(q.edits[i]));
	d.Idle(1);
	const std::string placed = Text(model);
	model.waits = true;                                  // a text waits: the ticks are the text's before
	// Delete.
	d.shell.View().selected_nodes.assign(1, q.select_node);
	PanelState().toast_texts.clear();
	d.Idle(1);
	d.Key("kDELETE");
	CHECK(Text(model) == placed);
	CHECK(ToldPending());
	// The gate's row moved up in the outline, right after the start.
	d.shell.View().selected_nodes.clear();
	d.Idle(2);
	float x, y, tx, ty;
	CHECK(d.TextAt("Gate", d.shell.Rects().outline, x, y));
	CHECK(d.TextAt("Start", d.shell.Rects().outline, tx, ty));
	PanelState().toast_texts.clear();
	d.Drag(x, y, x, ty + 2, 12);
	CHECK(Text(model) == placed);
	CHECK(ToldPending());
	// The run is done: the move goes through, and Delete gives the ticks back.
	model.waits = false;
	d.Idle(2);
	CHECK(d.TextAt("Gate", d.shell.Rects().outline, x, y));
	CHECK(d.TextAt("Start", d.shell.Rects().outline, tx, ty));
	d.Drag(x, y, x, ty + 2, 12);
	CHECK(Text(model) != placed);
	CHECK(model.Undo() && Text(model) == placed);
	d.Idle(1);
	d.shell.View().selected_nodes.assign(1, q.select_node);
	d.Idle(1);
	d.Key("kDELETE");
	CHECK(Text(model) == text);
}

static float YawOf(const CFakeModel& m, int node)
{
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	for (int i = nodes[node].first_item; i < nodes[node].end_item; ++i)
		if (m.Document().items[i].kind == eItemFunction && m.Document().items[i].info.opcode == tasg::opYawAbsolute) return m.Document().items[i].info.value;
	return 999;
}

static void yaw_keys_nudge_selected_node()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	const int gate = SelectGate35(d);
	d.Key("kPERIOD"); CHECK(close_to(YawOf(model, gate), -34.9f));
	d.Key("kRBRACKET"); CHECK(close_to(YawOf(model, gate), -33.9f));
	d.Key("kCOMMA"); CHECK(close_to(YawOf(model, gate), -34.f));
	d.Key("kLBRACKET"); CHECK(close_to(YawOf(model, gate), -35.f));
	CHECK(Text(model).find("yaw(-35)") != std::string::npos);
	// The timer keys on the timer row.
	const int timer = d.RowNodeWith("Timer 100 steps");
	d.shell.View().selected_nodes.assign(1, timer);
	d.Idle(1);
	d.Key("kADD"); CHECK(Text(model).find("waitPH(101)") != std::string::npos);
	d.Key("kSUBTRACT"); d.Key("kSUBTRACT"); CHECK(Text(model).find("waitPH(99)") != std::string::npos);
	// The hold keys toggle on the selection.
	d.shell.View().selected_nodes.assign(1, timer);
	d.Idle(1);
	const int before = CountOf(Text(model), "+back");
	d.Key("kNUMPAD5");
	CHECK(CountOf(Text(model), "+back") == before + 1);
}

// ---------------------------------------------------------------------------------------------
// Armed tiles and drops
// ---------------------------------------------------------------------------------------------
static void armed_tile_lands_on_outline_row()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	d.shell.View().armed_element = eElBack;
	d.Idle(1);
	float x, y;
	CHECK(d.TextAt("Timer 100 steps", d.shell.Rects().outline, x, y));
	const int before = CountOf(Text(model), "+back");
	d.Click(x, y);
	CHECK(CountOf(Text(model), "+back") == before + 1);
	CHECK(d.shell.View().armed_element == -1);                           // not sticky: disarmed
}

static void armed_tile_lands_on_timeline_tick()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	d.shell.View().armed_element = eElTimerSteps;
	d.Idle(1);
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
	const float x = floorf(TickToX(map, 260.f));
	const int tick = (int)floorf(XToTick(map, x) + 0.5f);
	const size_t rows = d.shell.Rows().size();
	const unsigned playhead = model.Playhead();
	d.Click(x, r.y0 + 70);
	CHECK(d.shell.Rows().size() == rows + 1);
	CHECK(model.Playhead() == playhead);                                 // placing is no seek
	const SNodeView* row = d.shell.View().selected_nodes.empty() ? 0 : d.Row(d.shell.View().selected_nodes[0]);
	CHECK(row && row->tick == tick);
}

static void palette_drop_on_timeline_and_outline()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	SRect tile;
	CHECK(d.TileRect(eElGate, tile));
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
	const size_t rows = d.shell.Rows().size();
	d.Drag((tile.x0 + tile.x1) * 0.5f, (tile.y0 + tile.y1) * 0.5f, floorf(TickToX(map, 280.f)), r.y0 + 70, 12);
	CHECK(d.shell.Rows().size() == rows + 1);
	const SNodeView* gate = d.shell.View().selected_nodes.empty() ? 0 : d.Row(d.shell.View().selected_nodes[0]);
	CHECK(gate && gate->title == "Gate" && gate->reached && abs(gate->tick - 280) <= 5);
	// Onto an outline row: Back on the timer.
	d.shell.View().palette_tab = eTabKeys;
	d.Idle(2);
	CHECK(d.TileRect(eElBack, tile));
	float x, y;
	CHECK(d.TextAt("Timer 100 steps", d.shell.Rects().outline, x, y));
	const int before = CountOf(Text(model), "+back");
	d.Drag((tile.x0 + tile.x1) * 0.5f, (tile.y0 + tile.y1) * 0.5f, x, y, 12);
	CHECK(CountOf(Text(model), "+back") == before + 1);
}

// ---------------------------------------------------------------------------------------------
// The empty script and the ideal session
// ---------------------------------------------------------------------------------------------
static const char* const kHint = "Hold a movement key on the start node to get the actor going";

static void empty_script_shows_hint_and_selects_start()
{
	CFakeModel model(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_empty\r\n\r\n"
		"[script_event]\r\nyaw(-44)\r\n");
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	CHECK(d.shell.Rows().size() == 1);
	CHECK(d.shell.View().selected_nodes.size() == 1 && d.shell.View().selected_nodes[0] == 0);
	const STextRun* hint = FindText(d.log, kHint);
	CHECK(hint != 0);
	if (hint)
	{
		const SPanelRects& r = d.shell.Rects();
		CHECK(hint->ink.y1 <= r.palette.y0);
		CHECK(hint->ink.x0 >= r.world.x0 && hint->ink.x1 <= r.world.x1);
		CHECK(TextUnclipped(*hint));
	}
	// The demo has no hint.
	CFakeModel demo;
	SDriver d2(&demo, &g_atlas);
	d2.Idle(3);
	CHECK(FindText(d2.log, kHint) == 0);
}

// A lift token is one wait item, one node and one row (design 2026-11-21-tas-elevator, 9).
static void lift_tokens_open_as_one_row(const char* token, const char* title)
{
	CFakeModel model(std::string(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_lift\r\n\r\n"
		"[script_event]\r\n+crouch;+back;") + token + ";waitPH(5);\r\n");
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	CHECK(d.shell.Rows().size() == 3);
	CHECK(HasRow(d, title, ""));
	CHECK(Text(model).find(std::string(";") + token + ";") != std::string::npos);
}

static void liftexit_opens_as_one_row() { lift_tokens_open_as_one_row("liftexit()", "Lift exit"); }
static void speed_gate_opens_as_one_row() { lift_tokens_open_as_one_row("velH(>=5)", "Speed H >= 5"); }
static void liftprimerfast_opens_as_one_row() { lift_tokens_open_as_one_row("liftprimerfast(back, forward, start=1.3)", "Lift primer fast back > forward start 1.3"); }
static void liftturn_opens_as_one_row() { lift_tokens_open_as_one_row("liftturn(6.74, key=back)", "Lift turn to 6.74 key back"); }
static void lazy_liftaccel_opens_as_one_row() { lift_tokens_open_as_one_row("liftaccel(back, lazyheight=55.13, cap=16)", "Lift accel lazy to 55.13 cap 16"); }

// A script with all eight lift tokens (plan Task 6; liftprimerfast and liftturn, design
// 2026-12-04-tas-elevator-optimizations, 11): one row each; selecting each row draws the
// inspector with its fields without an assertion.
static void lift_rows_select_and_draw()
{
	CFakeModel model(std::string(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_lift\r\n\r\n"
		"[script_event]\r\n+crouch;+forward;waitPH(60);velH(>=1);velV(<=0);liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01);"
		"liftaccel(back, 10, floor=0.63, cap=11.5, final=41);liftprimerfast(forward, back);liftturn(0);liftexit();waitPH(5);\r\n"));
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	CHECK(d.shell.Rows().size() == 11);
	static const char* const kTitles[8] = { "Speed H >= 1", "Speed V <= 0", "Lift primer forward > back", "Lift bounce x10 +0.02 -0.01", "Lift accel to 10 cap 11.5",
		"Lift primer fast forward > back", "Lift turn to 0", "Lift exit" };
	for (int k = 0; k < 8; ++k) CHECK(HasRow(d, kTitles[k], ""));
	const std::string before = Text(model);
	// The lift controls per row: liftaccel 14 (with the lazy switch), liftprimerfast 13 (its lead is optional),
	// liftturn 6 (the yaw, the key's switch and four keys), liftexit none.
	static const unsigned kControls[8] = { 2u, 2u, 12u, 9u, 14u, 13u, 6u, 0u };
	for (int node = 2; node <= 9; ++node)
	{
		d.shell.View().selected_nodes.assign(1, node);
		d.Idle(2);
		CHECK(d.shell.View().selected_nodes.size() == 1 && d.shell.View().selected_nodes[0] == node);
		CHECK(PanelState().ins_lift_names.size() == kControls[node - 2]);
	}
	CHECK(Text(model) == before);
}

static void opening_glides_from_the_eyes_to_follow()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(1);
	CHECK(d.shell.View().camera == eCameraFollow);
	const SCameraPose first = d.shell.Camera().Pose();
	CHECK(fabsf(first.position.y) < 0.5f);                               // at the actor's eyes (the actor stands at y 0 here)
	d.Idle(90);
	const SCameraPose later = d.shell.Camera().Pose();
	CHECK(later.position.y > 2.f);                                       // behind and above
	CHECK(!d.out.use_actor_camera && d.out.hide_hud);
	d.Key("k3");
	CHECK(d.out.use_actor_camera && d.out.hide_overlays);
	CHECK(Width(d.shell.Rects().outline) <= 0 && Width(d.shell.Rects().palette) <= 0 && Width(d.shell.Rects().timeline) > 0);
}

static void ideal_session()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	std::string why;
	unsigned hash = d.PathHash();
	CHECK(IdealStep(d, 1, why));
	CHECK(IdealStep(d, 2, why));
	CHECK(d.shell.Rows().size() == 1);
	CHECK(d.PathHash() != hash); hash = d.PathHash();
	CHECK(IdealStep(d, 3, why));
	CHECK(d.shell.Rows().size() == 2 && HasRow(d, "Gate", ""));
	CHECK(d.PathHash() != hash); hash = d.PathHash();
	CHECK(IdealStep(d, 4, why));
	const int gate = d.RowNodeWith("Gate");
	CHECK(gate > 0 && d.shell.View().selected_nodes.size() == 1 && d.shell.View().selected_nodes[0] == gate);
	CHECK(IdealStep(d, 5, why));
	CHECK(HasRow(d, "Strafe jump", ""));
	CHECK(d.PathHash() != hash); hash = d.PathHash();
	CHECK(IdealStep(d, 6, why));
	CHECK(d.PathHash() != hash); hash = d.PathHash();
	CHECK(IdealStep(d, 7, why));
	CHECK(d.PathHash() != hash); hash = d.PathHash();
	CHECK(IdealStep(d, 8, why));
	CHECK(model.Playing());
	if (!why.empty()) printf("  ideal session: %s\n", why.c_str());

	// The document, line by line.
	const std::vector<std::string> lines = Lines(Text(model));
	static const char* const kExpected[] = {
		"[script_stats]",
		"script_type = level",
		"level_name = l05_bar",
		"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)",
		"save_name = tas_bar_route_a",
		"",
		"[script_event]",
		"tas_strafebot 0; yaw(-44); pitch(25); +autosprint; +forward",     // the start keeps its items (the demo's pin included; Task 16: no side pin is added)
		"zone(-6.062, 1.5, 6.277 | 1, 1.5, 0.1, 44, 0)",                                         // the gate across the trail at tick 150 as the follow camera shows it: 2 m wide, 3 m high, 0.2 m thick
		"yaw(-24); +moveright; tas_strafebot 1; tas_strafebot_side 2; +jump; airborne(); -jump; ground(); waitPH(4)",   // the dial's -44 + 20, D, the strafe jump to the right
		"",
	};
	const size_t n = sizeof(kExpected) / sizeof(kExpected[0]);
	CHECK(lines.size() == n);
	for (size_t i = 0; i < n && i < lines.size(); ++i)
		if (lines[i] != kExpected[i]) { printf("  line %u: \"%s\", expected \"%s\"\n", (unsigned)i, lines[i].c_str(), kExpected[i]); CHECK(lines[i] == kExpected[i]); }
}

// ---------------------------------------------------------------------------------------------
// Fix round 1: Esc ends every drag, no key action during a drag, the selection after edits,
// the work range end
// ---------------------------------------------------------------------------------------------
// A frame with the left button held (or released) at (x, y), with a key pressed in it.
static void Held(SDriver& d, float x, float y, const char* key = 0, EKey ui_key = eKeyNone, bool release = false, bool ctrl = false)
{
	SShellInput in = d.Input(x, y);
	if (release) in.ui.released[0] = true; else in.ui.down[0] = true;
	if (key) { in.keys_pressed[0] = key; in.keys_pressed_count = 1; in.keys_held[0] = key; in.keys_held_count = 1; }
	if (ui_key != eKeyNone) { in.ui.keys[0] = ui_key; in.ui.key_count = 1; }
	in.ui.ctrl = ctrl;
	d.mx = x; d.my = y;
	d.Frame(in);
}

static void Press(SDriver& d, float x, float y)
{
	d.Frame(d.Input(x, y));
	SShellInput in = d.Input(x, y); in.ui.down[0] = in.ui.pressed[0] = true;
	d.mx = x; d.my = y;
	d.Frame(in);
}

static void EscHeld(SDriver& d, float x, float y) { Held(d, x, y, "kESCAPE", eKeyEscape); }

// No edit group is left open and the model is not interactive.
static bool Settled(const CCountingModel& m) { return m.groups_begun == m.groups_ended && !m.Interactive(); }

static void esc_drops_a_dragged_palette_tile_nowhere()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	SRect tile;
	CHECK(d.TileRect(eElGate, tile));
	const std::string text = Text(model);
	const size_t rows = d.shell.Rows().size();
	const float x0 = floorf((tile.x0 + tile.x1) * 0.5f), y0 = floorf((tile.y0 + tile.y1) * 0.5f), x1 = d.w * 0.5f, y1 = d.h * 0.45f;
	Press(d, x0, y0);
	for (int k = 1; k <= 8; ++k) Held(d, x0 + (x1 - x0) * k / 10.f, y0 + (y1 - y0) * k / 10.f);
	CHECK(d.shell.InProgress() == eShellBusyPaletteTile);
	EscHeld(d, x0 + (x1 - x0) * 0.9f, y0 + (y1 - y0) * 0.9f);
	CHECK(d.shell.InProgress() == eShellBusyNone);
	Held(d, x1, y1);
	Held(d, x1, y1, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(d.shell.Rows().size() == rows && Text(model) == text);        // dropped nowhere
	CHECK(!d.shell.View().menu_open);                                    // and Esc did nothing else
	CHECK(d.shell.View().armed_element == -1);
	// The same over the timeline and the outline.
	const SRect r = d.shell.Rects().timeline;
	Press(d, x0, y0);
	for (int k = 1; k <= 8; ++k) Held(d, x0 + (r.x0 + 300 - x0) * k / 8.f, y0 + (r.y0 + 70 - y0) * k / 8.f);
	EscHeld(d, r.x0 + 300, r.y0 + 70);
	Held(d, r.x0 + 300, r.y0 + 70, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(d.shell.Rows().size() == rows && Text(model) == text && !d.shell.View().menu_open);
	CHECK(Settled(model));
}

static void esc_cancels_an_outline_row_drag()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	float x, y;
	CHECK(d.TextAt("Timer 13 steps", d.shell.Rects().outline, x, y));
	const std::string text = Text(model);
	Press(d, x, y);
	for (int k = 1; k <= 8; ++k) Held(d, x, y + k * 20.f);
	CHECK(d.shell.InProgress() == eShellBusyOutlineRow);
	EscHeld(d, x, y + 170.f);
	Held(d, x, y + 180.f);
	Held(d, x, y + 180.f, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(Text(model) == text);
	CHECK(!d.shell.View().menu_open);
	CHECK(Settled(model));
}

static void esc_puts_a_pip_drag_back()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const int timer = d.RowNodeWith("Timer 100 steps");
	const std::string text = Text(model);
	const unsigned hash = d.PathHash();
	float x, y; PipOf(d, timer, x, y);
	Press(d, x, y);
	for (int k = 1; k <= 5; ++k) Held(d, x + k * 6.f, y);
	CHECK(Text(model) != text && model.Interactive());                   // the drag has changed the timer
	CHECK(d.shell.InProgress() == eShellBusyPip);
	EscHeld(d, x + 36.f, y);
	CHECK(Text(model) == text && d.PathHash() == hash);                  // back to the value at the press
	CHECK(Settled(model));
	for (int k = 7; k <= 9; ++k) Held(d, x + k * 6.f, y);
	Held(d, x + 54.f, y, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(Text(model) == text);
	CHECK(!d.shell.View().menu_open);
	CHECK(Settled(model));
}

static void esc_ends_a_scrub_where_it_began()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.Seek(40);
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
	const float x = floorf(TickToX(map, 200.f)), y = r.y0 + 70;
	Press(d, x, y);
	for (int k = 1; k <= 5; ++k) Held(d, x + k * 10.f, y);
	CHECK(d.shell.InProgress() == eShellBusyScrub);
	EscHeld(d, x + 60.f, y);
	CHECK(d.shell.InProgress() == eShellBusyNone);
	Held(d, x + 70.f, y);
	Held(d, x + 70.f, y, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(model.Playhead() == 40);                                       // no seek: the ghost went back to the playhead
	CHECK(!d.shell.View().menu_open);
}

static void esc_puts_the_work_end_flag_back()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.SetWorkEnd(300);
	d.Idle(2);
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
	const float x = floorf(TickToX(map, 300.f)) + 4, y = r.y0 + 6;
	Press(d, x, y);
	for (int k = 1; k <= 5; ++k) Held(d, x + k * 12.f, y);
	CHECK(model.WorkEnd() != 300);                                       // the flag follows the pointer
	CHECK(d.shell.InProgress() == eShellBusyWorkEnd);
	EscHeld(d, x + 72.f, y);
	CHECK(model.WorkEnd() == 300);
	Held(d, x + 90.f, y);
	Held(d, x + 90.f, y, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(model.WorkEnd() == 300);
	CHECK(!d.shell.View().menu_open);
}

// Presses the inspector's yaw dial of the selected row at its value and turns it by steps of 3 degrees.
static void TurnDial(SDriver& d, float from_deg, int steps, float& out_x, float& out_y)
{
	const SRect dial = PanelState().ins_dial;
	const float cx = (dial.x0 + dial.x1) * 0.5f, cy = (dial.y0 + dial.y1) * 0.5f, radius = (dial.x1 - dial.x0) * 0.3f, kDeg = 3.14159265f / 180.f;
	float a = from_deg * kDeg;
	Press(d, cx + sinf(a) * radius, cy - cosf(a) * radius);
	for (int k = 1; k <= steps; ++k) { a = (from_deg + k * 3.f) * kDeg; Held(d, cx + sinf(a) * radius, cy - cosf(a) * radius); }
	out_x = cx + sinf(a) * radius; out_y = cy - cosf(a) * radius;
}

static void esc_puts_an_inspector_dial_back()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	SelectGate35(d);
	const std::string text = Text(model);
	float x, y;
	TurnDial(d, -35.f, 4, x, y);
	CHECK(Text(model) != text && model.Interactive());
	CHECK(d.shell.InProgress() == eShellBusyInspector);
	EscHeld(d, x, y);
	CHECK(Text(model) == text);
	CHECK(!d.shell.View().menu_open);                                    // Esc did not open the menu
	CHECK(Settled(model));
	Held(d, x + 20, y + 10);
	Held(d, x + 20, y + 10, 0, eKeyNone, true);
	d.Idle(3);
	CHECK(Text(model) == text && !d.shell.View().menu_open && Settled(model));
	// A number field of the gate: dragged, then Esc.
	const SRect field = PanelState().ins_fields[0];
	CHECK(Width(field) > 0);
	const float fx = floorf((field.x0 + field.x1) * 0.5f), fy = floorf((field.y0 + field.y1) * 0.5f);
	Press(d, fx, fy);
	for (int k = 1; k <= 6; ++k) Held(d, fx + k * 8.f, fy);
	CHECK(Text(model) != text);
	EscHeld(d, fx + 56.f, fy);
	Held(d, fx + 64.f, fy, 0, eKeyNone, true);
	d.Idle(3);
	CHECK(Text(model) == text && !d.shell.View().menu_open && Settled(model));
}

// Q4 of play test 2: the play tester's tool sends every key with a middle click. A frame with the left
// button held and another button pressed (1 right, 2 middle), with Esc in it or not. The other button's
// press leaves the drag alone; Esc in the same frame, before it or after it ends exactly that drag.
static void HeldWithButton(SDriver& d, float x, float y, int button, bool press, bool esc)
{
	SShellInput in = d.Input(x, y);
	in.ui.down[0] = true;
	in.ui.down[button] = !press ? false : true;
	in.ui.pressed[button] = press;
	in.ui.released[button] = !press;
	if (esc) { in.keys_pressed[0] = "kESCAPE"; in.keys_pressed_count = 1; in.keys_held[0] = "kESCAPE"; in.keys_held_count = 1; in.ui.keys[0] = eKeyEscape; in.ui.key_count = 1; }
	d.mx = x; d.my = y;
	d.Frame(in);
}

static void esc_with_another_button_cancels_the_drag()
{
	for (int button = 1; button <= 2; ++button)
		for (int order = 0; order < 3; ++order)      // 0 the press and Esc in one frame, 1 the press first, 2 Esc first
		{
			// the inspector's yaw dial
			{
				CCountingModel model;
				SDriver d(&model, &g_atlas);
				SelectGate35(d);
				const std::string text = Text(model);
				float x, y;
				TurnDial(d, -35.f, 4, x, y);
				CHECK(Text(model) != text && d.shell.InProgress() == eShellBusyInspector);
				const std::string dragged = Text(model);
				if (order == 0) HeldWithButton(d, x, y, button, true, true);
				else if (order == 1)
				{
					HeldWithButton(d, x, y, button, true, false);
					CHECK(d.shell.InProgress() == eShellBusyInspector && Text(model) == dragged);      // the other button leaves the drag alone
					CHECK(!d.shell.View().menu_open);
					EscHeld(d, x, y);
				}
				else { EscHeld(d, x, y); HeldWithButton(d, x, y, button, true, false); }
				CHECK(Text(model) == text && d.shell.InProgress() == eShellBusyNone);
				CHECK(!d.shell.View().menu_open && Settled(model));
				Held(d, x + 10, y + 5, 0, eKeyNone, true);
				d.Idle(3);
				CHECK(Text(model) == text && !d.shell.View().menu_open && Settled(model));
			}
			// the timeline's scrub
			{
				CCountingModel model;
				SDriver d(&model, &g_atlas);
				d.Idle(2);
				model.Seek(40);
				const SRect r = d.shell.Rects().timeline;
				const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
				const float x = floorf(TickToX(map, 200.f)), y = r.y0 + 70;
				Press(d, x, y);
				for (int k = 1; k <= 5; ++k) Held(d, x + k * 10.f, y);
				CHECK(d.shell.InProgress() == eShellBusyScrub);
				if (order == 0) HeldWithButton(d, x + 50.f, y, button, true, true);
				else if (order == 1)
				{
					HeldWithButton(d, x + 50.f, y, button, true, false);
					CHECK(d.shell.InProgress() == eShellBusyScrub);
					CHECK(!d.shell.View().menu_open);
					EscHeld(d, x + 50.f, y);
				}
				else { EscHeld(d, x + 50.f, y); HeldWithButton(d, x + 50.f, y, button, true, false); }
				CHECK(d.shell.InProgress() == eShellBusyNone);
				Held(d, x + 60.f, y, 0, eKeyNone, true);
				d.Idle(2);
				CHECK(model.Playhead() == 40 && !d.shell.View().menu_open);
			}
		}
}

// R7 of play test 3: the play tester's tool sends a key as key down, a middle click (press and release),
// key up. Left press, move, Esc, then another button's press and release (in the Esc frame, after it, the
// press and the release in different frames), frames with the left button still held and moved, then the
// left release: the value is the one at the press and nothing is left open.
struct SOtherButton { bool press, down, release; };
static void FrameAfterEsc(SDriver& d, float x, float y, int button, const SOtherButton& other, bool esc_pressed, bool esc_held)
{
	SShellInput in = d.Input(x, y);
	in.ui.down[0] = true;
	if (button > 0) { in.ui.down[button] = other.down; in.ui.pressed[button] = other.press; in.ui.released[button] = other.release; }
	if (esc_pressed) { in.keys_pressed[0] = "kESCAPE"; in.keys_pressed_count = 1; in.ui.keys[0] = eKeyEscape; in.ui.key_count = 1; }
	if (esc_held) { in.keys_held[0] = "kESCAPE"; in.keys_held_count = 1; }
	d.mx = x; d.my = y;
	d.Frame(in);
}

// What follows the Esc frame (which carries the key, the left button held, and perhaps the other
// button's press and release at once): variant 0 the other button's click in the next frame, 1 in the Esc
// frame itself, 2 press and release in two later frames, 3 the click, then moves with the left button held.
static void EscThenClick(SDriver& d, float x, float y, int button, int variant, const std::string& want, const CCountingModel& model, bool timeline)
{
	const SOtherButton none = { false, false, false }, click = { true, false, true }, press = { true, true, false }, hold = { false, true, false }, up = { false, false, true };
	if (variant == 1) FrameAfterEsc(d, x, y, button, click, true, true);
	else FrameAfterEsc(d, x, y, 0, none, true, true);
	if (!timeline) CHECK(Text(model) == want);
	CHECK(d.shell.InProgress() == eShellBusyNone);
	if (variant == 0 || variant == 3) FrameAfterEsc(d, x, y, button, click, false, true);
	if (variant == 2) { FrameAfterEsc(d, x, y, button, press, false, true); FrameAfterEsc(d, x, y, button, hold, false, false); FrameAfterEsc(d, x, y, button, up, false, false); }
	if (!timeline) CHECK(Text(model) == want);
	FrameAfterEsc(d, x, y, 0, none, false, false);
	if (variant == 3) for (int k = 1; k <= 4; ++k) { FrameAfterEsc(d, x + k * 9.f, y + k * 3.f, 0, none, false, false); if (!timeline) CHECK(Text(model) == want); }
	CHECK(d.shell.InProgress() == eShellBusyNone && !d.shell.View().menu_open);
	CHECK(Settled(model));
	Held(d, x + 40.f, y, 0, eKeyNone, true);                              // the left release
	d.Idle(3);
	if (!timeline) CHECK(Text(model) == want);
	CHECK(Settled(model) && !d.shell.View().menu_open);
}

static void esc_then_another_button_then_the_release_keeps_the_value()
{
	for (int button = 1; button <= 2; ++button)
		for (int variant = 0; variant < 4; ++variant)
		{
			{   // the inspector's yaw dial
				CCountingModel model;
				SDriver d(&model, &g_atlas);
				SelectGate35(d);
				const std::string text = Text(model);
				float x, y;
				TurnDial(d, -35.f, 4, x, y);
				CHECK(Text(model) != text && d.shell.InProgress() == eShellBusyInspector);
				EscThenClick(d, x, y, button, variant, text, model, false);
			}
			{   // a number field of the gate
				CCountingModel model;
				SDriver d(&model, &g_atlas);
				SelectGate35(d);
				const std::string text = Text(model);
				const SRect field = PanelState().ins_fields[0];
				CHECK(Width(field) > 0);
				const float fx = floorf((field.x0 + field.x1) * 0.5f), fy = floorf((field.y0 + field.y1) * 0.5f);
				Press(d, fx, fy);
				for (int k = 1; k <= 6; ++k) Held(d, fx + k * 8.f, fy);
				CHECK(Text(model) != text && d.shell.InProgress() == eShellBusyInspector);
				EscThenClick(d, fx + 48.f, fy, button, variant, text, model, false);
			}
			{   // the timeline's scrub: no seek comes with the release
				CCountingModel model;
				SDriver d(&model, &g_atlas);
				d.Idle(2);
				model.Seek(40);
				const SRect r = d.shell.Rects().timeline;
				const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
				const float x = floorf(TickToX(map, 200.f)), y = r.y0 + 70;
				Press(d, x, y);
				for (int k = 1; k <= 5; ++k) Held(d, x + k * 10.f, y);
				CHECK(d.shell.InProgress() == eShellBusyScrub);
				EscThenClick(d, x + 50.f, y, button, variant, std::string(), model, true);
				CHECK(model.Playhead() == 40);
			}
		}
}

// Fix round 1 of Task 29 (R7): Esc and cancel_drag give back every open drag, whichever kind InProgress()
// names first, and while the left button holds a drag a press of another button starts nothing.
// A frame with the left button held at (x, y), another button pressed (or not), Esc in it or not.
static void DialDragThenOtherBusy(CCountingModel& model, SDriver& d, int variant, std::string& text, float& x, float& y)
{
	SelectGate35(d);
	text = Text(model);
	TurnDial(d, -35.f, 4, x, y);
	CHECK(Text(model) != text && d.shell.InProgress() == eShellBusyInspector);
	if (variant == 3) WorldState().drag = eWorldDragMove;                       // a second busy kind, made directly
}

static void esc_gives_back_every_open_drag()
{
	// variant 0: the other button's press over the world in the frame before Esc; 1: the press and Esc in
	// one frame (the frame input carries both: it has no order within a frame); 2: Esc, then the press in
	// the next frame; 3: a world drag as the second busy kind, made by the test; 4: a scrub as the second.
	for (int button = 1; button <= 2; ++button)
		for (int variant = 0; variant < 5; ++variant)
		{
			CCountingModel model;
			SDriver d(&model, &g_atlas);
			std::string text;
			float x, y;
			DialDragThenOtherBusy(model, d, variant, text, x, y);
			const float wx = d.shell.Rects().world.x0 + 40.f, wy = d.shell.Rects().world.y0 + 40.f;
			if (variant == 4) PanelState().tl_scrub = true;
			if (variant == 0) HeldWithButton(d, wx, wy, button, true, false);
			if (variant == 1) HeldWithButton(d, wx, wy, button, true, true);
			else if (variant == 2) { EscHeld(d, wx, wy); HeldWithButton(d, wx, wy, button, true, false); }
			else EscHeld(d, wx, wy);
			CHECK(d.shell.InProgress() == eShellBusyNone);
			CHECK(Text(model) == text);
			CHECK(Settled(model));
			CHECK(!PanelState().ins_group_open && !WorldState().group_open);
			Held(d, wx, wy);                                                       // frames with the left button still held
			HeldWithButton(d, wx + 10.f, wy, button, false, false);
			d.Idle(0);
			Held(d, wx + 20.f, wy, 0, eKeyNone, true);                              // the releases
			d.Idle(3);
			CHECK(Text(model) == text);
			CHECK(Settled(model));
			CHECK(!d.shell.View().menu_open);
		}
}

static void another_button_during_a_value_drag_starts_nothing()
{
	for (int button = 1; button <= 2; ++button)
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		model.Seek(40);
		const SRect r = d.shell.Rects().timeline;
		const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
		const float x = floorf(TickToX(map, 200.f)), y = r.y0 + 70;
		Press(d, x, y);
		for (int k = 1; k <= 5; ++k) Held(d, x + k * 10.f, y);
		CHECK(d.shell.InProgress() == eShellBusyScrub);
		const float first = d.shell.View().timeline_first_tick;
		HeldWithButton(d, x + 50.f, y, button, true, false);
		CHECK(!PanelState().tl_pan);                                                // no pan
		Held(d, x + 60.f, y);
		SShellInput in = d.Input(x + 80.f, y);
		in.ui.down[0] = true; in.ui.down[button] = true;
		d.mx = x + 80.f; d.my = y;
		d.Frame(in);
		CHECK(!PanelState().tl_pan && d.shell.View().timeline_first_tick == first);
		CHECK(d.shell.InProgress() == eShellBusyScrub);                              // and no second busy kind
	}
}

// A frame in which the game's input ended a drag from outside (SShellInput::cancel_drag): the button
// is up and the release, when the frame still has it, comes with it.
static void Cancelled(SDriver& d, float x, float y, int reason, bool with_release)
{
	SShellInput in = d.Input(x, y);
	if (with_release) in.ui.released[0] = true;
	in.cancel_drag = reason;
	d.mx = x; d.my = y;
	d.Frame(in);
}

// Fix round 2 (D4): a drag ended from outside is cancelled whole, as Esc cancels it, before a widget
// sees the release: the dial's group goes back to its begin with no undo step, a dragged tile is
// dropped nowhere; after a reload (reason 2) a toast says so, after a focus loss (1) none does.
static void a_drag_ended_from_outside_is_cancelled_whole()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	SelectGate35(d);
	const std::string text = Text(model);
	const bool could_undo = model.CanUndo();
	float x, y;
	TurnDial(d, -35.f, 4, x, y);
	CHECK(Text(model) != text && d.shell.InProgress() == eShellBusyInspector);
	Cancelled(d, x, y, 2, false);                                        // a reload: the release was in a dropped frame
	CHECK(d.shell.InProgress() == eShellBusyNone);
	CHECK(Text(model) == text && model.CanUndo() == could_undo && Settled(model));
	Held(d, x + 20, y + 10);                                             // the moves after it turn nothing
	d.Idle(3);
	CHECK(Text(model) == text && Settled(model));
	float tx, ty;
	CHECK(d.TextAt("drag cancelled: the session reloaded", MakeRect(0, 0, d.w, d.h), tx, ty, true) || d.TextAt("drag cancelled: the session reloaded", MakeRect(0, 0, d.w, d.h), tx, ty));
	// A focus loss with the release in the same frame: the same, without a toast of its own.
	TurnDial(d, -35.f, 4, x, y);
	CHECK(Text(model) != text);
	Cancelled(d, x, y, 1, true);
	d.Idle(3);
	CHECK(Text(model) == text && model.CanUndo() == could_undo && Settled(model));
	// A palette tile: dropped nowhere though the release came over the world.
	SRect tile;
	CHECK(d.TileRect(eElGate, tile));
	const size_t rows = d.shell.Rows().size();
	const float x0 = floorf((tile.x0 + tile.x1) * 0.5f), y0 = floorf((tile.y0 + tile.y1) * 0.5f), x1 = d.w * 0.5f, y1 = d.h * 0.45f;
	Press(d, x0, y0);
	for (int k = 1; k <= 8; ++k) Held(d, x0 + (x1 - x0) * k / 8.f, y0 + (y1 - y0) * k / 8.f);
	CHECK(d.shell.InProgress() == eShellBusyPaletteTile);
	Cancelled(d, x1, y1, 1, true);
	d.Idle(2);
	CHECK(d.shell.Rows().size() == rows && Text(model) == text && d.shell.InProgress() == eShellBusyNone);
	// Nothing in progress: the flag does nothing (no toast, no edit).
	Cancelled(d, x1, y1, 2, false);
	d.Idle(2);
	CHECK(Text(model) == text && Settled(model));
}

// Fix round 3: a reload that re-runs a tile's drop (the next frame is a boot's, with the flag) cancels
// nothing: the tile is placed, its drag is over, and no "drag cancelled" toast is shown.
static void a_reload_for_a_tile_drop_cancels_nothing()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	SRect tile;
	CHECK(d.TileRect(eElGate, tile));
	const size_t rows = d.shell.Rows().size();
	const float x0 = floorf((tile.x0 + tile.x1) * 0.5f), y0 = floorf((tile.y0 + tile.y1) * 0.5f), x1 = d.w * 0.5f, y1 = d.h * 0.45f;
	Press(d, x0, y0);
	for (int k = 1; k <= 8; ++k) Held(d, x0 + (x1 - x0) * k / 8.f, y0 + (y1 - y0) * k / 8.f);
	CHECK(d.shell.InProgress() == eShellBusyPaletteTile);
	Held(d, x1, y1, 0, eKeyNone, true);                                  // let go over the world: placed
	const std::string placed = Text(model);
	CHECK(d.shell.Rows().size() == rows + 1);
	SShellInput boot = d.Input(x1, y1);                                 // the boot's frame: no pointer, the reload's flag
	boot.ui.mouse_valid = false; boot.ui.mouse_x = boot.ui.mouse_y = 0;
	boot.cancel_drag = 2;
	d.Frame(boot);
	d.Idle(2);
	float tx, ty;
	CHECK(d.shell.InProgress() == eShellBusyNone && Text(model) == placed && d.shell.Rows().size() == rows + 1);
	CHECK(!d.TextAt("drag cancelled: the session reloaded", MakeRect(0, 0, (float)d.w, (float)d.h), tx, ty, true) && !d.TextAt("drag cancelled: the session reloaded", MakeRect(0, 0, (float)d.w, (float)d.h), tx, ty));
}

// Selects the demo's first gate and frames it in the free camera, so that its handles are on the screen.
static bool GateHandles(SDriver& d, float& out_x, float& out_y)
{
	d.Idle(2);
	const int gate = d.RowNodeWith("Gate");
	d.shell.View().selected_nodes.assign(1, gate);
	d.Key("k1");
	// The free camera 7 m above and 6 m to the side of the gate's sample, looking at it.
	const SNodeView* row = d.Row(gate);
	if (!row || row->tick < 0) return false;
	const SSample& s = d.model->Sample((size_t)row->tick);
	SVec eye = { s.pos[0] + 6.f, s.pos[1] + 7.f, s.pos[2] - 2.f }, at = { s.pos[0], s.pos[1] + 0.5f, s.pos[2] };
	const SVec dir = Normalize(Sub(at, eye));
	SCameraPose pose; pose.position = eye; pose.yaw = atan2f(dir.x, dir.z); pose.pitch = -asinf(dir.y); pose.fov_deg = 90;
	d.shell.Camera().SetPose(pose);
	d.Idle(5);
	const SWorldHandles& h = WorldState().handles;
	if (!h.gate) return false;
	out_x = h.move[0]; out_y = h.move[1];
	return Contains(d.shell.Rects().world, out_x, out_y);
}

static void esc_puts_a_world_gizmo_drag_back()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	float x, y;
	CHECK(GateHandles(d, x, y));
	const std::string text = Text(model);
	Press(d, x, y);
	for (int k = 1; k <= 6; ++k) Held(d, x + k * 10.f, y + k * 4.f);
	CHECK(Text(model) != text && model.Interactive());
	CHECK(d.shell.InProgress() == eShellBusyWorld);
	EscHeld(d, x + 70.f, y + 28.f);
	CHECK(Text(model) == text);
	CHECK(Settled(model));
	Held(d, x + 80.f, y + 32.f);
	Held(d, x + 80.f, y + 32.f, 0, eKeyNone, true);
	d.Idle(3);
	CHECK(Text(model) == text && !d.shell.View().menu_open && Settled(model));
}

static void esc_disarms_in_every_camera_mode()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	d.shell.View().armed_element = eElGate;
	d.Idle(1);
	d.Key("k3");
	CHECK(d.shell.View().camera == eCameraFirstPerson);
	d.shell.View().armed_element = eElGate;                              // armed in first person (by whatever path)
	d.Escape();
	CHECK(d.shell.View().armed_element == -1);
	CHECK(!d.shell.View().menu_open);
	const size_t rows = d.shell.Rows().size();
	const SRect r = d.shell.Rects().timeline;
	d.Click(floorf(r.x0 + Width(r) * 0.5f), r.y0 + 70);
	CHECK(d.shell.Rows().size() == rows);                                // a click on the timeline seeks, nothing is placed
	d.Escape();
	CHECK(d.shell.View().menu_open);                                     // nothing in progress: now the menu
	// Top view and free camera too.
	d.Escape();
	d.Key("k4");
	d.shell.View().armed_element = eElTimerSteps;
	d.Escape();
	CHECK(d.shell.View().armed_element == -1 && !d.shell.View().menu_open);
}

static void keys_wait_while_a_drag_is_in_progress()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const int timer = d.RowNodeWith("Timer 100 steps");
	float x, y; PipOf(d, timer, x, y);
	Press(d, x, y);
	for (int k = 1; k <= 4; ++k) Held(d, x + k * 6.f, y);
	const std::string mid = Text(model);
	const size_t rows = d.shell.Rows().size();
	const int gate = d.RowNodeWith("Gate", "-35");
	d.shell.View().selected_nodes.assign(1, gate);
	const ECameraMode camera = d.shell.View().camera;
	Held(d, x + 24.f, y, "kDELETE", eKeyDelete);
	Held(d, x + 24.f, y, "kZ", eKeyNone, false, true);
	Held(d, x + 24.f, y, "k3");
	Held(d, x + 24.f, y, "kSPACE");
	Held(d, x + 24.f, y, "kGRAVE");
	CHECK(d.shell.Rows().size() == rows && Text(model) == mid);          // no delete, no undo
	CHECK(d.shell.View().camera == camera && !model.Playing());
	CHECK(HasRow(d, "Gate", "-35"));
	for (int k = 5; k <= 10; ++k) Held(d, x + k * 6.f, y);
	CHECK(model.Interactive());
	Held(d, x + 60.f, y, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(HasRow(d, "Gate", "-35") && d.shell.Rows().size() == rows);
	CHECK(Text(model).find("waitPH(100)") == std::string::npos);         // the drag itself went on to its end
	CHECK(Settled(model));
	// After the drag the keys act again.
	d.Key("kDELETE");
	CHECK(!HasRow(d, "Gate", "-35"));
}

static void every_way_out_of_a_drag_closes_its_group()
{
	// The inspector hidden in the middle of a dial drag.
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		SelectGate35(d);
		float x, y;
		TurnDial(d, -35.f, 4, x, y);
		CHECK(model.Interactive() && model.groups_begun == model.groups_ended + 1);
		d.shell.View().show_inspector = false;
		Held(d, x, y);
		CHECK(Settled(model));
		Held(d, x, y, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Settled(model));
	}
	// The camera put in first person (the world layer stops) in the middle of a gizmo drag.
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		float x, y;
		CHECK(GateHandles(d, x, y));
		Press(d, x, y);
		for (int k = 1; k <= 6; ++k) Held(d, x + k * 10.f, y);
		CHECK(model.Interactive());
		d.shell.View().camera = eCameraFirstPerson;
		Held(d, x + 70.f, y);
		CHECK(Settled(model));
		Held(d, x + 70.f, y, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Settled(model));
	}
	// The dragged pip's row disappears (the document is loaded anew).
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		const int timer = d.RowNodeWith("Timer 100 steps");
		float x, y; PipOf(d, timer, x, y);
		Press(d, x, y);
		for (int k = 1; k <= 4; ++k) Held(d, x + k * 6.f, y);
		CHECK(model.Interactive());
		std::string text = Text(model);
		const size_t at = text.rfind("waitPH(");                        // the timer's line, the last one
		CHECK(at != std::string::npos);
		if (at != std::string::npos) text.erase(at);
		model.Load(text);
		const std::string loaded = Text(model);
		for (int k = 5; k <= 8; ++k) Held(d, x + k * 6.f, y);
		CHECK(Settled(model));
		CHECK(Text(model) == loaded);                                    // the drag wrote nothing more
		Held(d, x + 48.f, y, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Settled(model) && Text(model) == loaded);
	}
	// The session closes (the shell is attached to another model) in the middle of a dial drag.
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		SelectGate35(d);
		float x, y;
		TurnDial(d, -35.f, 4, x, y);
		CHECK(model.Interactive());
		CCountingModel other;
		d.model = &other;
		d.shell.Attach(&other, &d.world, &d.keys);
		CHECK(Settled(model));
		Held(d, x, y, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Settled(other));
	}
}

static std::string SelectedTitle(SDriver& d)
{
	const std::vector<int>& sel = d.shell.View().selected_nodes;
	if (sel.size() != 1) return "(none)";
	const SNodeView* r = d.Row(sel[0]);
	return r ? r->title + " " + r->detail : "(no row)";
}

static void selection_follows_the_rows_through_undo_and_redo()
{
	// The review's case: duplicate, undo, Delete.
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		SelectGate35(d);
		const std::string gate = SelectedTitle(d);
		d.Key("kD", true);
		d.Key("kZ", true);
		CHECK(SelectedTitle(d) == gate);
		const size_t rows = d.shell.Rows().size();
		d.Key("kDELETE");
		CHECK(d.shell.Rows().size() == rows - 1);
		bool timer_stays = false;                                        // nothing that was not selected (the timer that follows the gate took its ticks, fix round 3: it is longer)
		for (size_t i = 0; i < d.shell.Rows().size(); ++i) timer_stays = timer_stays || d.shell.Rows()[i].title.compare(0, 6, "Timer ") == 0;
		CHECK(timer_stays);
		CHECK(!HasRow(d, "Gate", "-35"));
	}
	// Three edits, then undo and redo step by step.
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		SelectGate35(d);
		// Edit 1 and 2 duplicate the gate (the copy is selected), edit 3 deletes the second copy.
		std::vector<std::vector<int> > at(1, d.shell.View().selected_nodes);
		d.Key("kD", true); at.push_back(d.shell.View().selected_nodes);
		d.Key("kD", true); at.push_back(d.shell.View().selected_nodes);
		d.Key("kDELETE"); at.push_back(d.shell.View().selected_nodes);
		CHECK(at[1].size() == 1 && at[2].size() == 1 && at[1] != at[0] && at[2] != at[1] && at[3].empty());
		CHECK(CountOf(Text(model), "yaw(-35)") == 2);
		d.Key("kZ", true); CHECK(d.shell.View().selected_nodes == at[2]);
		d.Key("kZ", true); CHECK(d.shell.View().selected_nodes == at[1]);
		d.Key("kZ", true); CHECK(d.shell.View().selected_nodes == at[0]);
		CHECK(SelectedTitle(d).find("Gate") == 0 && CountOf(Text(model), "yaw(-35)") == 1);
		d.Key("kY", true); CHECK(d.shell.View().selected_nodes == at[1]);
		d.Key("kY", true); CHECK(d.shell.View().selected_nodes == at[2]);
		d.Key("kY", true); CHECK(d.shell.View().selected_nodes.empty());
		// Delete after an undo removes the row that is selected, and only that one.
		d.Key("kZ", true);
		const size_t rows = d.shell.Rows().size();
		d.Key("kDELETE");
		CHECK(d.shell.Rows().size() == rows - 1 && CountOf(Text(model), "yaw(-35)") == 2);
	}
	// No snapshot for the revision the document is back at: nothing selected.
	{
		CFakeModel model;
		CHECK(model.Apply(MakeEdit(eEditDeleteNode, 1)));                // made before the shell saw the document
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		const int gate = d.RowNodeWith("Gate", "-35");
		d.shell.View().selected_nodes.assign(1, gate);
		d.Idle(1);
		d.Key("kZ", true);
		CHECK(d.shell.View().selected_nodes.empty());
	}
}

static void selection_follows_an_outline_reorder()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const int timer = d.RowNodeWith("Timer 100 steps");
	d.shell.View().selected_nodes.assign(1, timer);
	d.Idle(2);
	float x, y, gx, gy;
	CHECK(d.TextAt("Timer 100 steps", d.shell.Rects().outline, x, y));
	CHECK(d.TextAt("Timer 13 steps", d.shell.Rects().outline, gx, gy));
	const std::string text = Text(model);
	d.Drag(x, y, x, gy + 2, 12);                                         // the timer moved up, after the first gate's row
	CHECK(Text(model) != text);
	CHECK(SelectedTitle(d).find("Timer 100 steps") == 0);                // the moved row stays selected
	const size_t rows = d.shell.Rows().size();
	d.Key("kDELETE");
	CHECK(d.shell.Rows().size() == rows - 1);
	CHECK(!HasRow(d, "Timer 100 steps", ""));
	CHECK(HasRow(d, "Timer 13 steps", ""));
}

// Leaving with unsaved edits asks first, in the menu's panel (fix round 1 of Task 14).
static bool ClickCloses(SDriver& d, float x, float y, int& out_close)
{
	out_close = -1;
	SShellInput in = d.Input(x, y); d.Frame(in);
	in = d.Input(x, y); in.ui.down[0] = in.ui.pressed[0] = true; d.Frame(in); if (d.out.close_request >= 0) out_close = d.out.close_request;
	in = d.Input(x, y); in.ui.released[0] = true; d.Frame(in); if (d.out.close_request >= 0) out_close = d.out.close_request;
	in = d.Input(x, y); d.Frame(in); if (d.out.close_request >= 0) out_close = d.out.close_request;
	d.mx = x; d.my = y;
	return out_close >= 0;
}

// Task 18 of plan 2 (play test P19, P29): the question on leaving is a panel in the middle of the
// screen with its whole text, which takes the pointer from the panels under it; during a live run the
// menu (Esc) has "Stop the live run" first, and it stops the run.
static void the_leave_question_is_a_panel_in_the_middle()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	int close = -1;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	make_dirty(model);
	const std::string text = Text(model);
	d.Escape();
	CHECK(d.TextAt("Exit without saving", all, x, y, true));
	CHECK(!ClickCloses(d, x, y, close));
	CHECK(d.shell.LeaveConfirm() == 1);
	// The question whole (not shortened) and the line under it, in the middle of the screen.
	float qx = 0, qy = 0, lx = 0, ly = 0;
	CHECK(d.TextAt("Exit to the project browser without saving?", all, qx, qy, true));
	CHECK(d.TextAt("Unsaved changes will be lost.", all, lx, ly, true));
	CHECK(fabsf(qx - 960.f) < 400.f && fabsf(qy - 540.f) < 120.f && ly > qy);
	float cx = 0, cy = 0, dx = 0, dy = 0;
	CHECK(d.TextAt("Cancel", all, cx, cy, true) && d.TextAt("Discard and exit", all, dx, dy, true));
	CHECK(fabsf(cy - 540.f) < 120.f && dx < cx);                         // the buttons in a row, Cancel last
	// A press on the outline under the shade does not reach the outline: it is Cancel, back to the menu.
	const SRect outline = d.shell.Rects().outline;
	CHECK(!ClickCloses(d, outline.x0 + 20.f, outline.y0 + 60.f, close));
	CHECK(d.shell.LeaveConfirm() == 0 && d.shell.View().menu_open && Text(model) == text);
	// Main menu asks with its own question and three buttons.
	CHECK(d.TextAt("Main menu", all, x, y, true));
	CHECK(!ClickCloses(d, x, y, close));
	CHECK(d.shell.LeaveConfirm() == 2);
	CHECK(d.TextAt("Leave to the main menu?", all, x, y, true) && d.TextAt("Save and leave", all, x, y, true) && d.TextAt("Discard and leave", all, x, y, true));
	d.Escape();
	CHECK(d.shell.LeaveConfirm() == 0 && d.shell.View().menu_open);
}

static void esc_during_a_live_run_shows_its_stop()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	model.SetSessionTiming(true);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.Seek(150);
	d.Idle(1);
	CHECK(!d.TextAt("Stop the live run", all, x, y, true));               // no live run: no such item
	d.Key("kF5");
	CHECK(model.LiveRunning());
	d.Escape();
	CHECK(d.shell.View().menu_open && model.LiveRunning());
	CHECK(d.TextAt("Stop the live run", all, x, y, true));
	d.Click(x, y);
	d.Idle(2);
	CHECK(!model.LiveRunning() && model.Playhead() == 150 && !d.shell.View().menu_open);
}

static void make_dirty(CFakeModel& model)
{
	for (size_t i = 0; i < model.Document().items.size(); ++i)
		if (model.Document().items[i].info.opcode == tasg::opWaitPH)
		{
			model.Apply(MakeEdit(eEditSetValue, (int)i, 0, 0, model.Document().items[i].info.value + 10.f));
			return;
		}
}

static void leaving_with_unsaved_edits_asks_first()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	int close = -1;
	// Clean: both leave at once.
	for (int item = 0; item < 2; ++item)
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		CHECK(!model.Dirty());
		d.Escape();
		CHECK(d.TextAt(item ? "Main menu" : "Exit without saving", all, x, y, true));
		CHECK(ClickCloses(d, x, y, close) && close == item);
		CHECK(d.shell.LeaveConfirm() == 0);
	}
	// Dirty, Exit without saving: the step, Esc back to the menu, Cancel back to the menu, Discard and exit.
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		make_dirty(model);
		CHECK(model.Dirty());
		const std::string text = Text(model);
		d.Escape();
		CHECK(d.TextAt("Exit without saving", all, x, y, true));
		CHECK(!ClickCloses(d, x, y, close));
		CHECK(d.shell.LeaveConfirm() == 1 && !d.shell.View().menu_open);
		CHECK(d.TextAt("Unsaved changes will be lost.", all, x, y, true));
		CHECK(d.TextAt("Discard and exit", all, x, y, true));
		CHECK(!d.TextAt("Save and leave", all, x, y, true));
		d.Escape();
		CHECK(d.shell.LeaveConfirm() == 0 && d.shell.View().menu_open && d.out.close_request < 0);
		CHECK(d.TextAt("Exit without saving", all, x, y, true));
		CHECK(!ClickCloses(d, x, y, close));
		CHECK(d.TextAt("Cancel", all, x, y, true));
		CHECK(!ClickCloses(d, x, y, close));
		CHECK(d.shell.LeaveConfirm() == 0 && d.shell.View().menu_open && Text(model) == text && model.Dirty());
		CHECK(d.TextAt("Exit without saving", all, x, y, true));
		CHECK(!ClickCloses(d, x, y, close));
		CHECK(d.TextAt("Discard and exit", all, x, y, true));
		CHECK(ClickCloses(d, x, y, close) && close == (0 | kCloseDiscard)); // to the browser, the recovery copy discarded too
		CHECK(model.Dirty());                                               // nothing was saved
	}
	// Dirty, Main menu: Save and leave, Discard and leave.
	for (int save = 0; save < 2; ++save)
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		make_dirty(model);
		d.Escape();
		CHECK(d.TextAt("Main menu", all, x, y, true));
		CHECK(!ClickCloses(d, x, y, close));
		CHECK(d.shell.LeaveConfirm() == 2);
		CHECK(d.TextAt("Unsaved changes will be lost.", all, x, y, true));
		CHECK(d.TextAt("Cancel", all, x, y, true));
		CHECK(d.TextAt(save ? "Save and leave" : "Discard and leave", all, x, y, true));
		CHECK(ClickCloses(d, x, y, close) && close == (save ? 1 : 1 | kCloseDiscard));
		CHECK(model.Dirty() == !save);
	}
}

// Fix round 1 of Task 19 of plan 2: the menu's "Save over the outside change", listed while the last
// save was refused for a change of the file outside the editor, reaches the model's SaveOver, and the
// entry goes once the save over has been made.
static void menu_save_over_reaches_the_model()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	int close = -1;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	make_dirty(model);
	d.Escape();
	CHECK(!d.TextAt("Save over the outside change", all, x, y, true));
	d.Escape();
	model.outside_changed = true;
	d.Escape();
	CHECK(d.TextAt("Save over the outside change", all, x, y, true));
	CHECK(!ClickCloses(d, x, y, close));
	CHECK(model.save_overs == 1 && !model.Dirty() && !model.outside_changed);
	d.Escape();
	if (!d.shell.View().menu_open) d.Escape();
	CHECK(d.shell.View().menu_open && !d.TextAt("Save over the outside change", all, x, y, true));
}

// "Export script" in the menu: the name step offers the level's name, an export writes the script as it
// is now (the session stays dirty), a name that exists asks a second question, Esc and Cancel go back.
static bool ExportOpen(SDriver& d)
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	d.Escape();
	if (!d.TextAt("Export script", all, x, y, true)) return false;
	d.Click(x, y);
	d.Idle(2);
	return true;
}

static void export_offers_the_level_name()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ExportOpen(d));
	CHECK(d.shell.ExportStep() == 1 && !d.shell.View().menu_open);
	CHECK(d.TextAt("l05_bar-export.ltx", all, x, y, true));
	CHECK(d.TextAt("A new file: l05_bar-export.ltx", all, x, y, true));
	CHECK(d.TextAt("Into C:\\fake\\tas_exports\\", all, x, y, true));
}

// The shell calls Export once with the default name, the dialog closes, the fake writes the export text of the
// document (dirty: without a verdict), and the model stays dirty.
static void export_writes_the_script_as_it_is()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	make_dirty(model);
	CHECK(ExportOpen(d));
	d.Key("kRETURN", false, eKeyEnter);
	CHECK(model.exports == 1);
	CHECK(model.export_files["l05_bar-export.ltx"] == ExportScriptText(model.Document(), false, ""));   // unsaved edits: no verdict in it
	CHECK(model.Dirty() && d.shell.ExportStep() == 0);
	CHECK(Told("Exported to C:\\fake\\tas_exports\\l05_bar-export.ltx"));
}

static void export_asks_before_overwriting()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.export_files["l05_bar-export.ltx"] = "old";
	CHECK(ExportOpen(d));
	CHECK(d.TextAt("l05_bar-export.ltx exists already: exporting will overwrite its contents", all, x, y, true));
	d.Key("kRETURN", false, eKeyEnter);
	CHECK(d.shell.ExportStep() == 2 && model.export_files["l05_bar-export.ltx"] == "old" && model.exports == 0);
	CHECK(d.TextAt("Overwrite l05_bar-export.ltx?", all, x, y, true));
	d.Key("kRETURN", false, eKeyEnter);
	CHECK(d.shell.ExportStep() == 2 && model.exports == 0);
	CHECK(d.TextAt("Back", all, x, y, true));
	d.Click(x, y);
	CHECK(d.shell.ExportStep() == 1);
	CHECK(d.TextAt("Export", all, x, y, true));
	d.Click(x, y);
	CHECK(d.shell.ExportStep() == 2);
	CHECK(d.TextAt("Overwrite", all, x, y, true));
	d.Click(x, y);
	CHECK(model.exports == 1 && model.export_files["l05_bar-export.ltx"] == Text(model) && d.shell.ExportStep() == 0);
}

// A name the model cannot write: the failure is shown in the panel's status line (the toast is under the shade), the dialog stays.
// The outline's caption button opens the script text window; the window is a modal that shows the
// script's text, applies it as one undo step on Save, and keeps the editor's keys off while it is open.
static bool ScriptTextOpen(SDriver& d)
{
	const SRect o = d.shell.Rects().outline;
	d.Click(floorf(o.x1 - 20), floorf(o.y0 + 24));
	d.Idle(2);
	return d.shell.ScriptTextOpen();
}

static void script_text_window_opens_from_the_outline_button()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(!d.shell.ScriptTextOpen());
	CHECK(ScriptTextOpen(d));
	CHECK(d.TextAt("Script text", all, x, y, true));
	CHECK(d.TextAt("Ln 1, Col 1", all, x, y, true));
	CHECK(d.TextAt("Save", all, x, y, true) && d.TextAt("Discard", all, x, y, true));
	const std::string first = Lines(Text(model))[0];
	CHECK(d.TextAt(first.c_str(), all, x, y, true));
	CHECK(model.script_text_calls == 0);
	d.Click(10, 10);                                            // a press outside does nothing
	CHECK(d.shell.ScriptTextOpen());
	// ... and the text keeps the focus: typing still goes in.
	d.Key("kZ", false, eKeyNone, "x");
	CHECK(d.TextAt("Ln 1, Col 2", all, x, y, true));
	CHECK(d.TextAt("Discard", all, x, y, true));
	d.Click(1900, 1060);                                     // somewhere on the shade
	CHECK(d.shell.ScriptTextOpen());
	d.Key("kZ", false, eKeyNone, "y");
	CHECK(d.TextAt("Ln 1, Col 3", all, x, y, true));
}

static void script_text_refused_save_click_keeps_the_focus()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	d.Key("kZ", false, eKeyNone, "x");
	model.script_text_refuse = true;
	CHECK(d.TextAt("Save", all, x, y, true));
	d.Click(x, y);
	d.Idle(2);
	CHECK(model.script_text_calls == 1 && d.shell.ScriptTextOpen());
	d.Key("kZ", false, eKeyNone, "y");
	CHECK(d.TextAt("Ln 1, Col 3", all, x, y, true));
}

static void script_text_save_applies_one_undo_step()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model, other;
	make_dirty(other);
	const std::string before = Text(model), after = Text(other);
	CHECK(before != after);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	d.Key("kA", true, eKeySelectAll);
	std::string cp;
	Utf8ToCp1251(after, cp);
	ui::widgets_detail::g_clipboard_local = cp;
	d.Key("kV", true, eKeyPaste);
	CHECK(d.TextAt("Save", all, x, y, true));
	d.Click(x, y);
	d.Idle(2);
	CHECK(model.script_text_calls == 1 && !d.shell.ScriptTextOpen());
	CHECK(Text(model) == after);
	CHECK(Told("Script text applied"));
	CHECK(d.model->Undo() && Text(model) == before && !model.CanUndo());
}

static void script_text_refusal_keeps_the_window_open()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	d.Key("kZ", false, eKeyNone, "x");
	model.script_text_refuse = true;
	d.Key("kS", true, eKeySave);                                // Ctrl+S is Save
	CHECK(model.script_text_calls == 1 && d.shell.ScriptTextOpen());
	CHECK(d.TextAt("Not applied: refused by the test", all, x, y, true));
	CHECK(Told("Not applied: refused by the test"));
	CHECK(!model.CanUndo());
	d.Key("kZ", false, eKeyNone, "y");                          // a change of the text clears the reason
	CHECK(d.TextAt("Ln 1, Col 3", all, x, y, true));
}

static void script_text_discard_and_esc()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	// Esc closes an unchanged text, Save with an unchanged text closes without a model call.
	CHECK(ScriptTextOpen(d));
	d.Escape();
	CHECK(!d.shell.ScriptTextOpen());
	CHECK(ScriptTextOpen(d));
	CHECK(d.TextAt("Save", all, x, y, true));
	d.Click(x, y);
	d.Idle(2);
	CHECK(!d.shell.ScriptTextOpen() && model.script_text_calls == 0);
	// With changes Esc only says what to do; Discard closes and forgets.
	CHECK(ScriptTextOpen(d));
	d.Key("kZ", false, eKeyNone, "x");
	d.Escape();
	CHECK(d.shell.ScriptTextOpen());
	CHECK(d.TextAt("Unsaved changes: Save or Discard", all, x, y, true));
	CHECK(d.TextAt("Discard", all, x, y, true));
	d.Click(x, y);
	d.Idle(2);
	CHECK(!d.shell.ScriptTextOpen() && model.script_text_calls == 0 && !model.CanUndo());
	CHECK(ScriptTextOpen(d));                                   // reopened: the discarded edit is gone
	CHECK(d.TextAt("Ln 1, Col 1", all, x, y, true));
	CHECK(d.TextAt(Lines(Text(model))[0].c_str(), all, x, y, true));
}

static void script_text_holds_the_editor_keys_off()
{
	CFakeModel model;
	make_dirty(model);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	CHECK(model.CanUndo());
	d.Key("kZ", true, eKeyUndo);                                // the text area's own undo, not the editor's
	CHECK(model.CanUndo() && d.shell.ScriptTextOpen());
	d.Escape();
	CHECK(!d.shell.ScriptTextOpen());
	d.Key("kZ", true);                                          // closed: the editor's Ctrl+Z works again
	CHECK(!model.CanUndo());
}

static void script_text_of_a_read_only_script_cannot_be_saved()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model("not a script at all");
	CHECK(model.Document().read_only);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	d.Key("kZ", false, eKeyNone, "x");
	d.Key("kS", true, eKeySave);
	CHECK(d.shell.ScriptTextOpen() && model.script_text_calls == 0);
	CHECK(d.TextAt("Save", all, x, y, true));
	d.Click(x, y);
	d.Idle(2);
	CHECK(d.shell.ScriptTextOpen() && model.script_text_calls == 0);
	d.Escape();                                                 // typing changed nothing: Esc closes
	CHECK(!d.shell.ScriptTextOpen());
}

// The script of the line-end and character-set tests: a comment line first, then the demo's header and events.
static std::string TextScript(const std::string& comment_utf8, const char* eol)
{
	const std::string base =
		"// " + comment_utf8 + "\n"
		"[script_stats]\n"
		"script_type = level\n"
		"level_name = l05_bar\n"
		"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\n"
		"save_name = tas_bar_route_a\n"
		"\n"
		"[script_event]\n"
		"tas_strafebot 0; yaw(-44); pitch(25); +autosprint; +forward\n"
		"waitPH(118)\n"
		"waitPH(100); -forward\n";
	std::string out;
	for (size_t i = 0; i < base.size(); ++i)
	{
		if (base[i] == '\n') out += eol; else out += base[i];
	}
	return out;
}

static void script_text_keeps_crlf_line_ends()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model(TextScript("note", "\r\n"));
	CHECK(!model.Document().read_only);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	d.Key("kE", false, eKeyEnd);
	CHECK(d.TextAt("Ln 1, Col 8", all, x, y, true));            // "// note" has 7 characters: no '\r' in the window
	d.Key("kZ", false, eKeyNone, "x");
	d.Key("kS", true, eKeySave);
	CHECK(model.script_text_calls == 1 && !d.shell.ScriptTextOpen());
	const std::string saved = Text(model);
	CHECK(saved.find("// notex\r\n") == 0);
	size_t lf = 0, crlf = 0;
	for (size_t i = 0; i < saved.size(); ++i)
		if (saved[i] == '\n') { ++lf; if (i > 0 && saved[i - 1] == '\r') ++crlf; }
	CHECK(lf > 5 && lf == crlf);
}

static void script_text_keeps_lf_line_ends()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model(TextScript("note", "\n"));
	CHECK(!model.Document().read_only);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	d.Key("kE", false, eKeyEnd);
	d.Key("kZ", false, eKeyNone, "x");
	CHECK(d.TextAt("Ln 1, Col 9", all, x, y, true));
	d.Key("kS", true, eKeySave);
	CHECK(model.script_text_calls == 1 && !d.shell.ScriptTextOpen());
	const std::string saved = Text(model);
	CHECK(saved.find("// notex\n") == 0 && saved.find('\r') == std::string::npos);
}

static void script_text_round_trips_cyrillic()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	const std::string hello = "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82";   // Privet
	CFakeModel model(TextScript(hello, "\r\n"));
	CHECK(!model.Document().read_only);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	std::string shown;
	Utf8ToCp1251("// " + hello, shown);
	CHECK(shown.size() == 9 && d.TextAt(shown.c_str(), all, x, y, true));       // one byte a letter in the window
	d.Key("kE", false, eKeyEnd);
	d.Key("kZ", false, eKeyNone, "!");
	d.Key("kS", true, eKeySave);
	CHECK(model.script_text_calls == 1 && !d.shell.ScriptTextOpen());
	CHECK(Text(model).find("// " + hello + "!\r\n") == 0);
}

static void script_text_with_unshowable_characters_is_read_only()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model(TextScript("smile \xF0\x9F\x98\x80 \xE4\xB8\xAD", "\r\n"));
	CHECK(!model.Document().read_only);
	const std::string before = Text(model);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ScriptTextOpen(d));
	CHECK(d.TextAt("Read-only: the script has characters that Windows-1251 cannot show", all, x, y, true));
	d.Key("kZ", false, eKeyNone, "x");
	d.Key("kS", true, eKeySave);
	CHECK(d.shell.ScriptTextOpen() && model.script_text_calls == 0);
	CHECK(d.TextAt("Save", all, x, y, true));
	d.Click(x, y);
	d.Idle(2);
	CHECK(model.script_text_calls == 0 && Text(model) == before);
}

static void export_failure_shows_in_the_panel()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.export_refuse = true;
	CHECK(ExportOpen(d));
	d.Key("kRETURN", false, eKeyEnter);
	CHECK(d.shell.ExportStep() == 1 && model.exports == 0);
	CHECK(d.TextAt("Cannot export: cannot write C:\\fake\\tas_exports\\x.tmp", all, x, y, true));
	CHECK(!d.TextAt("A new file: l05_bar-export.ltx", all, x, y, true));
	d.Key("kM", false, eKeyNone, "other");                      // a new name is a new try
	CHECK(d.TextAt("A new file: other.ltx", all, x, y, true));
}

static void export_typed_name()
{
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ExportOpen(d));
	d.Key("kM", false, eKeyNone, "my_route");
	d.Key("kRETURN", false, eKeyEnter);
	CHECK(model.exports == 1 && model.export_files.count("my_route.ltx") == 1 && d.shell.ExportStep() == 0);
	CHECK(ExportOpen(d));
	d.Key("kA", false, eKeyNone, "a/b");
	CHECK(d.TextAt("the name must have 1 to 60 characters of A-Z, a-z, 0-9, _, - and . before .ltx", MakeRect(0, 0, 1920, 1080), x, y, true));
	d.Key("kRETURN", false, eKeyEnter);
	CHECK(model.exports == 1 && d.shell.ExportStep() == 1);
}

static void export_cancel_returns_to_the_menu()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(ExportOpen(d));
	d.Escape();
	CHECK(d.shell.ExportStep() == 0 && d.shell.View().menu_open && model.exports == 0);
	d.Escape();
	CHECK(ExportOpen(d));
	CHECK(d.TextAt("Cancel", all, x, y, true));
	d.Click(x, y);
	CHECK(d.shell.ExportStep() == 0 && d.shell.View().menu_open && model.exports == 0);
	d.Escape();
	model.export_files["l05_bar-export.ltx"] = "old";
	CHECK(ExportOpen(d));
	d.Key("kRETURN", false, eKeyEnter);
	CHECK(d.shell.ExportStep() == 2);
	d.Escape();
	CHECK(d.shell.ExportStep() == 1 && model.exports == 0);
}

static void export_keeps_the_editor_keys()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.export_files["l05_bar-export.ltx"] = "old";          // so that Enter reaches step 2
	CHECK(ExportOpen(d));
	d.Key("kSPACE");                                            // step 1: the name field has the focus
	CHECK(!model.Playing());
	d.Key("kRETURN", false, eKeyEnter);
	CHECK(d.shell.ExportStep() == 2);
	d.Key("kSPACE");                                            // step 2: no field is focused, the dialog still keeps the keys
	CHECK(!model.Playing());
	d.Escape();
	d.Escape();
	d.Escape();
	CHECK(d.shell.ExportStep() == 0 && !d.shell.View().menu_open);
	d.Key("kSPACE");
	CHECK(model.Playing());
}

// Fix round 2 (question 2, M4): "Save and exit to browser" and "Save and leave" save as the save key
// does and then leave; with verify on save the menu's panel says "Verifying the saved script..." and
// offers "Leave now" while the verification runs, and the session leaves by itself once the verdict
// is stored; "Leave now" and Esc leave at once, with no verification stored.
static void save_and_leave_waits_for_the_verification()
{
	const SRect all = MakeRect(0, 0, 1920, 1080);
	float x, y;
	int close = -1;
	for (int way = 0; way < 4; ++way)
	{
		CFakeModel model;
		model.SetSessionTiming(true);
		model.verify_on_save = way < 3;
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		make_dirty(model);
		d.Escape();
		if (way == 2)
		{
			CHECK(d.TextAt("Main menu", all, x, y, true));
			CHECK(!ClickCloses(d, x, y, close));
			CHECK(d.TextAt("Save and leave", all, x, y, true));
		}
		else CHECK(d.TextAt("Save and exit to browser", all, x, y, true));
		const bool closed = ClickCloses(d, x, y, close);
		CHECK(!model.Dirty());                                              // saved as the save key saves
		if (way == 3) { CHECK(closed && close == 0); continue; }            // verify on save off: at once
		CHECK(!closed && d.shell.LeaveWaiting() == (way == 2 ? 1 : 0) && model.SaveVerifying());
		CHECK(d.TextAt("Verifying the saved script...", all, x, y, true));
		CHECK(d.TextAt("Leave now", all, x, y, true));
		if (way == 1)
		{
			CHECK(ClickCloses(d, x, y, close) && close == 0);               // Leave now
			CHECK(!model.verified_save);
			continue;
		}
		bool left = false;
		for (int i = 0; i < CFakeModel::kFakeLiveFrames + 5 && !left; ++i) { d.Idle(1); if (d.out.close_request >= 0) { left = true; close = d.out.close_request; } }
		CHECK(left && close == (way == 2 ? 1 : 0) && model.verified_save);
		CHECK(d.shell.LeaveWaiting() < 0);
	}
	// Esc during the wait leaves at once.
	CFakeModel model;
	model.SetSessionTiming(true);
	model.verify_on_save = true;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	d.Escape();
	CHECK(d.TextAt("Save and exit to browser", all, x, y, true));
	CHECK(!ClickCloses(d, x, y, close));
	CHECK(d.shell.LeaveWaiting() == 0);
	SShellInput in = d.Input(d.mx, d.my);
	in.keys_pressed[0] = "kESCAPE"; in.keys_pressed_count = 1; in.ui.keys[0] = eKeyEscape; in.ui.key_count = 1;
	d.Frame(in);
	CHECK(d.out.close_request == 0 && !model.verified_save && !d.shell.View().menu_open);
}

static void work_range_end_is_set_from_the_menu()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	CHECK(model.WorkEnd() == UINT_MAX);
	// The menu, opened while the pointer is over the timeline at tick 350.
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
	const float x = floorf(TickToX(map, 350.f));
	const int tick = (int)floorf(XToTick(map, x) + 0.5f);
	d.MoveTo(x, r.y0 + 70);
	d.Escape();
	CHECK(d.shell.View().menu_open);
	float mx, my;
	CHECK(!d.TextAt("Remove work range end", MakeRect(0, 0, d.w, d.h), mx, my, true));
	CHECK(d.TextAt("Set work range end here", MakeRect(0, 0, d.w, d.h), mx, my, true));
	d.Click(mx, my);
	CHECK((int)model.WorkEnd() == tick);
	// Nothing hovered: at the playhead.
	model.Seek(500);
	d.MoveTo(d.w * 0.5f, 20);
	d.Escape();
	CHECK(d.TextAt("Set work range end here", MakeRect(0, 0, d.w, d.h), mx, my, true));
	d.Click(mx, my);
	CHECK(model.WorkEnd() == 500);
	// The flag is shown on the timeline and can be dragged there.
	d.Idle(2);
	const float fx = floorf(TickToX(map, 500.f)) + 4, fy = r.y0 + 6;
	d.Drag(fx, fy, fx - 60, fy, 6);
	CHECK(model.WorkEnd() < 500 && model.WorkEnd() != UINT_MAX);
	// Removed through the menu.
	d.MoveTo(d.w * 0.5f, 20);
	d.Escape();
	CHECK(d.TextAt("Remove work range end", MakeRect(0, 0, d.w, d.h), mx, my, true));
	d.Click(mx, my);
	CHECK(model.WorkEnd() == UINT_MAX);
}

// The settings page (spec 11.1): opened from the menu's Settings entry inside the menu's panel; a
// click on a choice changes the model's setting; Esc and Back return to the menu.
static void settings_page_opens_from_the_menu()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const SRect all = MakeRect(0, 0, d.w, d.h);
	float x, y;
	d.MoveTo(d.w * 0.5f, 20);
	d.Escape();
	CHECK(d.shell.View().menu_open);
	CHECK(d.TextAt("Settings", all, x, y, true));
	d.Click(x, y);
	CHECK(d.shell.View().menu_open && d.shell.View().settings_open);
	d.Idle(1);
	CHECK(d.TextAt("Grid step", all, x, y, true) && d.TextAt("Angle step", all, x, y, true) && d.TextAt("Verify on save", all, x, y, true));
	CHECK(d.TextAt("15\xB0", all, x, y, true) && d.TextAt("off", all, x, y, true));
	CHECK(!d.TextAt("Resume", all, x, y, true));
	CHECK(d.TextAt("0.25 m", all, x, y, true));
	d.Click(x, y);
	CHECK(model.setting_choice[0] == 1);
	d.Idle(1);
	CHECK(d.shell.View().grid_step == 0.25f);                         // the view's step is the model's setting
	CHECK(d.shell.View().settings_open);
	CHECK(d.TextAt("off", all, x, y, true));
	d.Click(x, y);
	CHECK(model.setting_choice[2] == 1);
	// The pace of a verification (fix round 3 of plan 1 Task 12, P2): real time by default, fast on a click.
	d.Idle(1);
	CHECK(d.TextAt("Verify pace", all, x, y, true) && d.TextAt("real time", all, x, y, true));
	CHECK(d.TextAt("fast", all, x, y, true));
	d.Click(x, y);
	CHECK(model.setting_choice[3] == 1);
	// Esc: back to the menu, which stays open.
	d.Escape();
	CHECK(d.shell.View().menu_open && !d.shell.View().settings_open);
	d.Idle(1);
	CHECK(d.TextAt("Resume", all, x, y, true));
	// Back, too.
	CHECK(d.TextAt("Settings", all, x, y, true));
	d.Click(x, y);
	d.Idle(1);
	CHECK(d.shell.View().settings_open);
	CHECK(d.TextAt("Back", all, x, y, true));
	d.Click(x, y);
	CHECK(d.shell.View().menu_open && !d.shell.View().settings_open);
	// A second Esc closes the menu.
	d.Escape();
	CHECK(!d.shell.View().menu_open);
}

// The prediction mode (plan 3 Task 9): the menu lists it with its state before Settings; a click
// switches the model between the frozen and the live prediction, and the entry then names the mode in
// force (the prediction chip's tooltip says it too: tas_panels_test, topbar_shows_the_live_prediction).
static void prediction_mode_in_the_menu()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const SRect all = MakeRect(0, 0, d.w, d.h);
	float x, y, sx, sy;
	d.MoveTo(d.w * 0.5f, 20);
	d.Escape();
	CHECK(d.shell.View().menu_open);
	CHECK(d.TextAt("Settings", all, sx, sy, true));
	CHECK(d.TextAt("Prediction: frozen", all, x, y, true));
	CHECK(y < sy);                                                    // listed before Settings
	d.Click(x, y);
	CHECK(model.LivePrediction());
	CHECK(!d.shell.View().menu_open);                                 // the menu closes as after any item
	d.Idle(1);
	d.MoveTo(d.w * 0.5f, 20);
	d.Escape();
	CHECK(d.shell.View().menu_open);
	CHECK(d.TextAt("Prediction: live", all, x, y, true));
	d.Click(x, y);
	CHECK(!model.LivePrediction());
	d.MoveTo(d.w * 0.5f, 20);
	d.Escape();
	CHECK(d.TextAt("Prediction: frozen", all, x, y, true));
}

// The "Run live past this" button of an item horizon advances the world (plan 3 Task 9): to the tick
// after the item's, where the item has run.
class CItemHorizonModel : public CFakeModel {
public:
	virtual void Status(SStatusView& out) const
	{
		CFakeModel::Status(out);
		out.horizon = eHorizonItem; out.status = eStatusPredictedTo; out.tick = (unsigned)SampleCount() - 1; out.reason = "console: snd_volume_music 0";
	}
};

static void run_live_past_an_item_advances()
{
	CItemHorizonModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	d.shell.View().timeline_first_tick = 0;                         // the whole path in the timeline, the horizon at its end
	d.shell.View().timeline_ticks_visible = (float)model.SampleCount() + 100;
	d.Idle(2);
	float x, y;
	CHECK(d.TextAt("Run live past this", MakeRect(0, 0, d.w, d.h), x, y));
	if (!d.TextAt("Run live past this", MakeRect(0, 0, d.w, d.h), x, y)) return;
	d.Click(x, y);
	CHECK(model.advances == 1 && model.advance_node == -1 && model.advance_tick == (unsigned)model.SampleCount());
}

// Spec W10 (plan 1 Task 16, additions 3): with a node whose wait the prediction did not resolve by the
// item's tick, "Run live past this" advances to the first such node, not to a tick.
class CEarlyItemHorizonModel : public CFakeModel {
public:
	unsigned horizon_tick;
	CEarlyItemHorizonModel() : horizon_tick(0) {}
	virtual void Status(SStatusView& out) const
	{
		CFakeModel::Status(out);
		out.horizon = eHorizonItem; out.status = eStatusPredictedTo; out.tick = horizon_tick; out.reason = "console: snd_volume_music 0";
	}
};

static void run_live_past_an_item_advances_to_the_next_node()
{
	CEarlyItemHorizonModel model;
	// The second node with a wait: the item lies on the tick before its wait resolves.
	std::vector<SNode> nodes; BuildNodes(model.Document(), nodes);
	int target = -1, waits = 0;
	for (size_t k = 1; k < nodes.size() && target < 0; ++k)
		if (nodes[k].wait_item >= 0 && model.TokenTick(nodes[k].wait_item) > 1 && ++waits == 2) target = (int)k;
	CHECK(target > 0);
	if (target <= 0) return;
	model.horizon_tick = (unsigned)model.TokenTick(nodes[target].wait_item) - 1;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	d.shell.View().timeline_first_tick = 0;
	d.shell.View().timeline_ticks_visible = (float)model.SampleCount() + 100;
	d.Idle(2);
	float x, y;
	CHECK(d.TextAt("Run live past this", MakeRect(0, 0, d.w, d.h), x, y));
	if (!d.TextAt("Run live past this", MakeRect(0, 0, d.w, d.h), x, y)) return;
	d.Click(x, y);
	CHECK(model.advances == 1 && model.advance_node == target && model.advance_tick == UINT_MAX);
}

// The values of a gate's zone in the script text: the first zone(...) line that differs from before.
static bool ChangedZone(const std::string& before, const std::string& after, tasg::SZone& out)
{
	const std::vector<std::string> a = Lines(before), b = Lines(after);
	for (size_t i = 0; i < b.size(); ++i)
	{
		if (i < a.size() && a[i] == b[i]) continue;
		const size_t at = b[i].find("zone(");
		if (at == std::string::npos) continue;
		memset(&out, 0, sizeof(out));
		return sscanf(b[i].c_str() + at, "zone(%f, %f, %f | %f, %f, %f, %f, %f)", &out.center.x, &out.center.y, &out.center.z,
			&out.extents.x, &out.extents.y, &out.extents.z, &out.yaw_deg, &out.pitch_deg) == 8;
	}
	return false;
}

static bool MultipleOf(float value, float step) { const float q = value / step; return fabsf(q - floorf(q + 0.5f)) < 1e-3f; }

// Spec 11.4: grid snapping and angle snapping use the steps of the settings: a grid-snapped move
// with step 0.25 lands on multiples of 0.25 (not all of 0.5), an angle snap with step 15 on
// multiples of 15.
static void snapping_uses_the_steps_of_the_settings()
{
	{
		CFakeModel model;
		model.SettingSet(0, 1);                                        // 0.25 m
		SDriver d(&model, &g_atlas);
		float x, y;
		CHECK(GateHandles(d, x, y));
		d.shell.View().snap = eSnapGrid; d.shell.View().snap_on = true;
		d.Idle(1);
		CHECK(d.shell.View().grid_step == 0.25f);
		bool quarter = false;
		for (int k = 1; k <= 4; ++k)
		{
			const std::string text = Text(model);
			const SWorldHandles& h = WorldState().handles;
			const float hx = h.move[0], hy = h.move[1];
			Press(d, hx, hy);
			for (int s = 1; s <= 5; ++s) Held(d, hx + s * 7.f * k, hy + s * 3.f);
			Held(d, hx + 35.f * k, hy + 15.f, 0, eKeyNone, true);
			d.Idle(2);
			tasg::SZone z;
			CHECK(ChangedZone(text, Text(model), z));
			CHECK(MultipleOf(z.center.x, 0.25f) && MultipleOf(z.center.z, 0.25f));
			if (!MultipleOf(z.center.x, 0.5f) || !MultipleOf(z.center.z, 0.5f)) quarter = true;
		}
		CHECK(quarter);
	}
	{
		CFakeModel model;
		model.SettingSet(1, 2);                                        // 15 degrees
		SDriver d(&model, &g_atlas);
		float x, y;
		CHECK(GateHandles(d, x, y));
		d.shell.View().snap = eSnapGrid; d.shell.View().snap_on = true;
		d.Idle(1);
		CHECK(d.shell.View().angle_step == 15.f);
		const std::string text = Text(model);
		const SWorldHandles& h = WorldState().handles;
		// The yaw ring's handle carried round the gate's base by about 50 degrees on the screen.
		const float tx = h.turn[0], ty = h.turn[1], cx = h.move[0], cy = h.move[1];
		const float vx = tx - cx, vy = ty - cy;
		Press(d, tx, ty);
		float px = tx, py = ty;
		for (int s = 1; s <= 8; ++s)
		{
			const float a = 0.11f * s;
			px = cx + vx * cosf(a) - vy * sinf(a); py = cy + vx * sinf(a) + vy * cosf(a);
			Held(d, px, py);
		}
		Held(d, px, py, 0, eKeyNone, true);
		d.Idle(2);
		tasg::SZone z;
		const bool changed = ChangedZone(text, Text(model), z);
		CHECK(changed);
		if (!changed) printf("  ... turn %g %g, text before\n%s\nafter\n%s\n", tx, ty, text.c_str(), Text(model).c_str());
		CHECK(z.yaw_deg != 0 && MultipleOf(z.yaw_deg, 15.f));
		if (!MultipleOf(z.yaw_deg, 15.f)) printf("  ... yaw %g\n", z.yaw_deg);
	}
	{
		// The inspector's yaw dial with Shift held snaps to the same angle step (X7): -35 turned to
		// about -20 lands on -15 or -30, never on -20 or -25 (a step of 5).
		CFakeModel model;
		model.SettingSet(1, 2);                                        // 15 degrees
		SDriver d(&model, &g_atlas);
		SelectGate35(d);
		CHECK(d.shell.View().angle_step == 15.f);
		const SRect dial = PanelState().ins_dial;
		CHECK(Width(dial) > 0);
		const float cx = (dial.x0 + dial.x1) * 0.5f, cy = (dial.y0 + dial.y1) * 0.5f, radius = (dial.x1 - dial.x0) * 0.3f, kDeg = 3.14159265f / 180.f;
		float a = -35.f * kDeg;
		Press(d, cx + sinf(a) * radius, cy - cosf(a) * radius);
		for (int k = 1; k <= 5; ++k)
		{
			a = (-35.f + k * 3.f) * kDeg;
			const float px = cx + sinf(a) * radius, py = cy - cosf(a) * radius;
			SShellInput in = d.Input(px, py);
			in.ui.down[0] = true; in.ui.shift = true;
			if (k == 5) { in.ui.down[0] = false; in.ui.released[0] = true; }
			d.mx = px; d.my = py;
			d.Frame(in);
		}
		d.Idle(2);
		const std::string text = Text(model);
		const bool snapped = text.find("yaw(-15)") != std::string::npos || text.find("yaw(-30)") != std::string::npos;
		CHECK(snapped);
		if (!snapped) printf("  ... dial text\n%s\n", text.c_str());
	}
}

// Minor findings of the review.
static void no_bound_key_acts_while_typing()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	SelectGate35(d);
	const SRect label = PanelState().ins_label;
	CHECK(Width(label) > 0);
	d.Click(label);
	CHECK(d.shell.Context().KeysTaken());
	const std::string text = Text(model);
	const unsigned playhead = model.Playhead();
	const size_t rows = d.shell.Rows().size();
	d.Key("kSPACE", false, eKeyNone, " ");
	d.Key("kDELETE", false, eKeyDelete);
	d.Key("kT", false, eKeyNone, "t");
	d.Key("kZ", true);
	d.Key("kRIGHT", false, eKeyRight);
	CHECK(Text(model) == text && model.Playhead() == playhead && d.shell.Rows().size() == rows && !model.Playing());
	d.Escape();
	CHECK(Text(model) == text);
}

static void hint_only_while_the_start_holds_no_movement_key()
{
	CFakeModel moving(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_empty\r\n\r\n"
		"[script_event]\r\nyaw(-44); +forward\r\n");
	SDriver d(&moving, &g_atlas);
	d.Idle(3);
	CHECK(d.shell.Rows().size() == 1);
	CHECK(FindText(d.log, kHint) == 0);
}

static void next_and_previous_node_step_through_rows()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const int timer = d.RowNodeWith("Timer 16 steps"), jump = d.RowNodeWith("Strafe jump");
	CHECK(timer > 0 && jump > 0 && d.Row(timer)->tick == d.Row(jump)->tick);    // two rows on one tick
	d.shell.View().selected_nodes.assign(1, timer);
	d.Idle(1);
	d.Key("kNEXT");
	CHECK(d.shell.View().selected_nodes.size() == 1 && d.shell.View().selected_nodes[0] == d.shell.Rows()[d.RowIndex(timer) + 1].node);
	d.Key("kPRIOR");
	CHECK(d.shell.View().selected_nodes.size() == 1 && d.shell.View().selected_nodes[0] == timer);
}

static void loop_runs_at_real_time_and_wraps_at_the_path_end()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	model.Play(0.25f); model.Pause();                                    // the play speed is a quarter
	const int last = d.shell.Rows()[d.shell.Rows().size() - 1].node;    // the last row: its loop ends at the path's end
	d.shell.View().selected_nodes.assign(1, last);
	d.Idle(1);
	d.Key("kL");
	CHECK(model.Playing() && model.PlaySpeed() == 1.f);
	const int tick = d.Row(last)->tick;
	model.Seek((unsigned)model.SampleCount() - 1);                       // play stopped at the end
	d.Idle(2);
	CHECK((int)model.Playhead() == tick && model.Playing());
}

// Ruling 5: the opening view. The follow camera looks down at an angle to the direction of travel;
// every disc stands inside the world; no jump label is cut or lies on a disc or another label.
static void opening_view_reads_at_once()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.mx = d.w * 0.8f; d.my = d.h * 0.62f;
	d.Idle(90);
	const SCameraPose pose = d.shell.Camera().Pose();
	const float kDeg = 3.14159265f / 180.f;
	CHECK(pose.pitch > 30 * kDeg && pose.pitch < 50 * kDeg);
	const SSample& a = model.Sample(0);
	const SSample& b = model.Sample(100);
	const float heading = atan2f(b.pos[0] - a.pos[0], b.pos[2] - a.pos[2]);
	float off = fabsf(pose.yaw - heading);
	while (off > 3.14159265f) off = fabsf(off - 2 * 3.14159265f);
	CHECK(off > 25 * kDeg && off < 80 * kDeg);                           // not straight behind the actor
	const SRect world = d.shell.Rects().world;
	const SWorldState& ws = WorldState();
	const float r = kWorldDiscR * d.scale;
	CHECK(ws.disc_nodes.size() >= 5);
	for (size_t k = 0; k < ws.disc_nodes.size(); ++k)
		CHECK(ws.disc_xy[k * 2] - r >= world.x0 && ws.disc_xy[k * 2] + r <= world.x1 && ws.disc_xy[k * 2 + 1] - r >= world.y0 && ws.disc_xy[k * 2 + 1] + r <= world.y1);
	std::vector<SRect> labels;
	for (size_t i = 0; i < d.log.texts.size(); ++i)
		if (d.log.texts[i].text.compare(0, 5, "jump ") == 0 && d.log.texts[i].ink.y0 < world.y1) labels.push_back(d.log.texts[i].ink);
	CHECK(!labels.empty());
	for (size_t i = 0; i < labels.size(); ++i)
	{
		const SRect& l = labels[i];
		CHECK(l.x0 >= world.x0 && l.x1 <= world.x1 && l.y0 >= world.y0 && l.y1 <= world.y1);
		for (size_t k = 0; k < ws.disc_nodes.size(); ++k)
		{
			const float x = ws.disc_xy[k * 2], y = ws.disc_xy[k * 2 + 1];
			CHECK(!(l.x0 < x + r && x - r < l.x1 && l.y0 < y + r && y - r < l.y1));
		}
		for (size_t j = i + 1; j < labels.size(); ++j) CHECK(!(l.x0 < labels[j].x1 && labels[j].x0 < l.x1 && l.y0 < labels[j].y1 && labels[j].y0 < l.y1));
	}
}

// ---------------------------------------------------------------------------------------------
// Fix round 2: the selection is stored with every history step, a cancelled drag leaves nothing
// to redo, Esc during the drags not tested before
// ---------------------------------------------------------------------------------------------
// The pip of a row on a timeline zoomed in to 60 ticks: a drag's first frames (under half a tick)
// change nothing.
static void ZoomedPipOf(SDriver& d, int node, float& x, float& y)
{
	const SNodeView* row = d.Row(node);
	SViewState& v = d.shell.View();
	v.timeline_ticks_visible = 60.f;
	v.timeline_first_tick = (float)(row->tick - 30);
	d.Idle(2);
	const SRect r = d.shell.Rects().timeline;
	const STimelineMap map = TimelineMapOf(r, d.scale, v);
	x = floorf(TickToX(map, (float)row->tick) + 0.5f);
	y = r.y0 + kTimelinePipY;
}

// Fix round 1 of Task 20 of plan 2: at a tick length of 2 physics steps a waitPH changes by 2 steps a
// tick, as the world's wheel does: the timer keys change waitPH(100) by one tick, and a pip dragged 10
// ticks moves the timer's node 10 ticks (before, 10 steps: 5 ticks, the pip at half the pointer's speed).
static void timer_keys_and_pip_count_steps_at_tick_length_2()
{
	{
		CFakeModel model;
		model.SetTickLength(2);
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		const int timer = d.RowNodeWith("Timer 100 steps");
		CHECK(timer > 0);
		if (timer <= 0) return;
		d.shell.View().selected_nodes.assign(1, timer);
		d.Idle(1);
		d.Key("kADD"); CHECK(Text(model).find("waitPH(102)") != std::string::npos);
		d.Key("kSUBTRACT"); d.Key("kSUBTRACT"); CHECK(Text(model).find("waitPH(98)") != std::string::npos);
	}
	{
		CFakeModel model;
		model.SetTickLength(2);
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		const int timer = d.RowNodeWith("Timer 100 steps");
		CHECK(timer > 0);
		if (timer <= 0) return;
		float x, y;
		ZoomedPipOf(d, timer, x, y);
		const int tick_before = d.Row(timer)->tick;
		const SRect r = d.shell.Rects().timeline;
		const STimelineMap map = TimelineMapOf(r, d.scale, d.shell.View());
		const float x1 = floorf(TickToX(map, (float)(tick_before + 10)) + 0.5f);
		d.Drag(x, y, x1, y, 10);
		d.Idle(2);
		const SNodeView* row = d.Row(timer);
		CHECK(row != 0);
		if (!row) return;
		CHECK(row->tick >= tick_before + 9 && row->tick <= tick_before + 11);
		std::vector<SNode> nodes; BuildNodes(model.Document(), nodes);
		const float value = model.Document().items[nodes[timer].wait_item].info.value;
		CHECK(fmodf(value, 2.f) == 0.f && value >= 118.f && value <= 122.f);
	}
}

// The gate that turns to -35 selected and duplicated (a step whose selection is the gate), then the
// timer of 100 steps selected. Returns the timer's node; gate is the selection before Ctrl+D.
static int DuplicateGateSelectTimer(SDriver& d, std::vector<int>& gate)
{
	SelectGate35(d);
	gate = d.shell.View().selected_nodes;
	d.Key("kD", true);
	const int timer = d.RowNodeWith("Timer 100 steps");
	d.shell.View().selected_nodes.assign(1, timer);
	d.Idle(2);
	return timer;
}

// A pip drag on a zoomed-in timeline: the frame its group opens in changes nothing.
static void ZoomedPipDrag(SDriver& d, int timer, float& x, float& y, const std::string& before)
{
	ZoomedPipOf(d, timer, x, y);
	Press(d, x, y);
	Held(d, x + 5.f, y);
	CHECK(Text(*d.model) == before && d.shell.InProgress() == eShellBusyPip);      // the first drag frame changed nothing
	for (int k = 1; k <= 4; ++k) Held(d, x + 5.f + k * 20.f, y);
	CHECK(Text(*d.model) != before);
}

static void selection_of_a_drag_whose_first_frame_changes_nothing()
{
	// (a) Esc: the text as before the drag, the timer still selected.
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		std::vector<int> gate;
		const int timer = DuplicateGateSelectTimer(d, gate);
		const std::string before = Text(model);
		float x, y;
		ZoomedPipDrag(d, timer, x, y, before);
		EscHeld(d, x + 85.f, y);
		Held(d, x + 85.f, y, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Text(model) == before && Settled(model));
		CHECK(d.shell.View().selected_nodes == std::vector<int>(1, timer));
	}
	// (b) Released, then undo: the timer, then the gate.
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		std::vector<int> gate;
		const int timer = DuplicateGateSelectTimer(d, gate);
		const std::string before = Text(model);
		float x, y;
		ZoomedPipDrag(d, timer, x, y, before);
		Held(d, x + 85.f, y, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Text(model) != before && Settled(model));
		d.Key("kZ", true);
		CHECK(Text(model) == before);
		CHECK(d.shell.View().selected_nodes == std::vector<int>(1, timer));
		d.Key("kZ", true);
		CHECK(d.shell.View().selected_nodes == gate);
	}
}

// (c) Two Ctrl+D in one frame (a low frame rate, key repeat): each is a step with its own selection.
static void selection_of_two_edits_in_one_frame()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	const int gate = SelectGate35(d);
	d.Key("kD", true);
	const std::vector<int> copy1 = d.shell.View().selected_nodes;
	SShellInput in = d.Input(d.mx, d.my);
	in.keys_pressed[0] = "kD"; in.keys_pressed[1] = "kD"; in.keys_pressed_count = 2;
	in.ui.ctrl = true;
	d.Frame(in);
	d.Idle(1);
	CHECK(gate == 6 && copy1 == std::vector<int>(1, 7) && d.shell.View().selected_nodes == std::vector<int>(1, 9));
	d.Key("kZ", true); CHECK(d.shell.View().selected_nodes == std::vector<int>(1, 8));
	d.Key("kZ", true); CHECK(d.shell.View().selected_nodes == std::vector<int>(1, 7));
	d.Key("kZ", true); CHECK(d.shell.View().selected_nodes == std::vector<int>(1, 6));
	CHECK(CountOf(Text(model), "yaw(-35)") == 1);
}

// A model that refuses the next edits it is given (a value the document does not take).
class CRefusingModel : public CCountingModel {
public:
	int refuse;
	CRefusingModel() : refuse(0) {}
	virtual bool Apply(const SEdit& edit, std::string* out_error = 0)
	{
		if (refuse > 0) { --refuse; if (out_error) *out_error = "refused by the test"; return false; }
		return CCountingModel::Apply(edit, out_error);
	}
};

// (d) An inspector drag whose first edit is refused and whose second is accepted: its step keeps the
// row selected before the drag.
static void selection_of_a_drag_whose_first_edit_is_refused()
{
	CRefusingModel model;
	SDriver d(&model, &g_atlas);
	SelectGate35(d);
	d.Key("kD", true);                                                   // a step whose selection is the gate
	const std::vector<int> copy = d.shell.View().selected_nodes;         // the copy, selected
	const std::string before = Text(model);
	model.refuse = 1;
	float x, y;
	TurnDial(d, -35.f, 4, x, y);
	CHECK(model.refuse == 0 && Text(model) != before);
	Held(d, x, y, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(Settled(model) && d.shell.View().selected_nodes == copy);
	d.Key("kZ", true);
	CHECK(Text(model) == before);
	CHECK(d.shell.View().selected_nodes == copy);
}

// Ruling 2: Esc puts a drag back and leaves nothing to redo; what was undone before it can still be redone.
static void a_cancelled_drag_leaves_nothing_to_redo()
{
	// Drag, Esc, Ctrl+Y.
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		const int timer = d.RowNodeWith("Timer 100 steps");
		const std::string text = Text(model);
		float x, y; PipOf(d, timer, x, y);
		Press(d, x, y);
		for (int k = 1; k <= 5; ++k) Held(d, x + k * 6.f, y);
		CHECK(Text(model) != text);
		EscHeld(d, x + 36.f, y);
		Held(d, x + 36.f, y, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Text(model) == text && Settled(model));
		CHECK(!model.CanRedo());
		d.Key("kY", true);
		CHECK(Text(model) == text);
	}
	// An edit, Ctrl+Z, a drag, Esc, Ctrl+Y: the edit is redone.
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		SelectGate35(d);
		const std::string text = Text(model);
		d.Key("kDELETE");
		const std::string deleted = Text(model);
		CHECK(deleted != text && d.shell.View().selected_nodes.empty());
		d.Key("kZ", true);
		CHECK(Text(model) == text && HasRow(d, "Gate", "-35"));
		const int timer = d.RowNodeWith("Timer 100 steps");
		float x, y; PipOf(d, timer, x, y);
		Press(d, x, y);
		for (int k = 1; k <= 5; ++k) Held(d, x + k * 6.f, y);
		CHECK(Text(model) != text);
		EscHeld(d, x + 36.f, y);
		Held(d, x + 36.f, y, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Text(model) == text && Settled(model));
		d.Key("kY", true);
		CHECK(Text(model) == deleted);
		CHECK(d.shell.View().selected_nodes.empty());                    // the selection after the delete
		d.Key("kZ", true);
		CHECK(Text(model) == text && SelectedTitle(d).find("Gate") == 0);
	}
}

// Minor findings: Esc during an inspector chip drag, the world dial and an Alt drag.
static void esc_ends_an_inspector_chip_drag()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	// A row with two chips at least.
	bool found = false;
	for (size_t i = 0; i < d.shell.Rows().size() && !found; ++i)
	{
		d.shell.View().selected_nodes.assign(1, d.shell.Rows()[i].node);
		d.Idle(2);
		found = PanelState().ins_chip_rects.size() >= 2;
	}
	CHECK(found);
	if (!found) return;
	const SRect a = PanelState().ins_chip_rects[0], b = PanelState().ins_chip_rects[1];
	const float ax = a.x0 + 8, ay = floorf((a.y0 + a.y1) * 0.5f), bx = b.x1 - 20, by = floorf((b.y0 + b.y1) * 0.5f);
	const std::string text = Text(model);
	Press(d, ax, ay);
	for (int k = 1; k <= 4; ++k) Held(d, ax + (bx - ax) * k / 5.f, ay + (by - ay) * k / 5.f);
	CHECK(d.shell.InProgress() == eShellBusyInspector);
	EscHeld(d, bx, by);
	CHECK(d.shell.InProgress() == eShellBusyNone);
	Held(d, bx, by);
	Held(d, bx, by, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(Text(model) == text && !d.shell.View().menu_open && Settled(model));
}

// The gate that turns to -35 selected and framed in the free camera, so that its yaw dial is on the screen.
static bool GateDial(SDriver& d, float& out_x, float& out_y)
{
	const int gate = SelectGate35(d);
	d.Key("k1");
	const SNodeView* row = d.Row(gate);
	if (!row || row->tick < 0) return false;
	const SSample& s = d.model->Sample((size_t)row->tick);
	SVec eye = { s.pos[0] + 4.f, s.pos[1] + 9.f, s.pos[2] - 3.f }, at = { s.pos[0], s.pos[1], s.pos[2] };
	const SVec dir = Normalize(Sub(at, eye));
	SCameraPose pose; pose.position = eye; pose.yaw = atan2f(dir.x, dir.z); pose.pitch = -asinf(dir.y); pose.fov_deg = 90;
	d.shell.Camera().SetPose(pose);
	d.Idle(5);
	const SWorldHandles& h = WorldState().handles;
	if (!h.dial) return false;
	out_x = floorf(h.dial_knob[0]); out_y = floorf(h.dial_knob[1]);
	return Contains(d.shell.Rects().world, out_x, out_y);
}

static void esc_puts_a_world_dial_back()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	float x, y;
	CHECK(GateDial(d, x, y));
	const std::string text = Text(model);
	Press(d, x, y);
	for (int k = 1; k <= 6; ++k) Held(d, x + k * 12.f, y + k * 6.f);
	CHECK(Text(model) != text && model.Interactive());
	CHECK(d.shell.InProgress() == eShellBusyWorld);
	EscHeld(d, x + 84.f, y + 42.f);
	CHECK(Text(model) == text && Settled(model));
	Held(d, x + 90.f, y + 45.f);
	Held(d, x + 90.f, y + 45.f, 0, eKeyNone, true);
	d.Idle(3);
	CHECK(Text(model) == text && !d.shell.View().menu_open && Settled(model));
	d.Key("kY", true);
	CHECK(Text(model) == text);                                          // nothing to redo
}

static void esc_puts_an_alt_drag_back()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	SelectGate35(d);
	const SRect w = d.shell.Rects().world;
	const float x = floorf((w.x0 + w.x1) * 0.5f), y = floorf(w.y0 + Height(w) * 0.7f);
	const std::string text = Text(model);
	d.Frame(d.Input(x, y));
	{ SShellInput in = d.Input(x, y); in.ui.alt = true; in.ui.down[0] = in.ui.pressed[0] = true; d.Frame(in); }
	for (int k = 1; k <= 6; ++k) { SShellInput in = d.Input(x + k * 10.f, y); in.ui.alt = true; in.ui.down[0] = true; d.Frame(in); }
	CHECK(Text(model) != text && model.Interactive());
	CHECK(d.shell.InProgress() == eShellBusyWorld);
	{ SShellInput in = d.Input(x + 70.f, y); in.ui.alt = true; in.ui.down[0] = true; in.keys_pressed[0] = "kESCAPE"; in.keys_pressed_count = 1; in.ui.keys[0] = eKeyEscape; in.ui.key_count = 1; d.Frame(in); }
	CHECK(Text(model) == text && Settled(model));
	{ SShellInput in = d.Input(x + 80.f, y); in.ui.alt = true; in.ui.down[0] = true; d.Frame(in); }
	{ SShellInput in = d.Input(x + 80.f, y); in.ui.alt = true; in.ui.released[0] = true; d.Frame(in); }
	d.mx = x + 80.f; d.my = y;
	d.Idle(3);
	CHECK(Text(model) == text && !d.shell.View().menu_open && Settled(model));
	d.Key("kY", true);
	CHECK(Text(model) == text);                                          // nothing to redo
}

// "Set work range end here" with the pointer on the trail in the world.
static void work_range_end_is_set_at_a_world_hover()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.mx = d.w * 0.8f; d.my = d.h * 0.62f;
	d.Idle(90);
	CHECK(model.Playhead() == 0);
	int tick = -1; float x = 0, y = 0;
	for (int t = 150; t < 400 && tick < 0; t += 10)
	{
		float sx, sy;
		if (d.ScreenOf(model.Sample((size_t)t).pos, sx, sy) && Contains(d.shell.Rects().world, sx, sy) && !Contains(d.shell.Rects().outline, sx, sy) && !Contains(d.shell.Rects().inspector, sx, sy) && !Contains(d.shell.Rects().palette, sx, sy)) { tick = t; x = floorf(sx); y = floorf(sy); }
	}
	CHECK(tick > 0);
	if (tick < 0) return;
	d.MoveTo(x, y);
	d.Idle(1);
	d.Escape();
	CHECK(d.shell.View().menu_open);
	float mx, my;
	CHECK(d.TextAt("Set work range end here", MakeRect(0, 0, d.w, d.h), mx, my, true));
	d.Click(mx, my);
	CHECK(model.WorkEnd() != UINT_MAX && abs((int)model.WorkEnd() - tick) <= 5);
}

// Ruling 4: a copied row keeps what the user put into it. Nodes: 0 the start (on pinned off, the side
// not pinned); 1 the take-off of a strafed jump with the ambient side and two keys for this jump only
// (2 airborne, 3 ground, 4 its wait after landing); 5 the user turns the bot on; 6 the user turns it
// off; 7 a plain jump (8, 9, 10); 11 releases W.
static const char* const kCopyScript =
	"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_copy\r\n\r\n"
	"[script_event]\r\ntas_strafebot 0; yaw(-44); +forward\r\n"
	"waitPH(50); +moveleft; +back; tas_strafebot 1; +jump; airborne(); -jump; ground(); -moveleft; -back; tas_strafebot 0; waitPH(4)\r\n"
	"waitPH(60); tas_strafebot 1; use\r\n"
	"waitPH(60); tas_strafebot 0; use\r\n"
	"waitPH(60); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"
	"waitPH(30); -forward\r\n";

static std::string CopyOf(const CFakeModel& m, int node)
{
	SRowCopy c;
	if (!CopyRow(m.Document(), node, c)) return "(none)";
	std::string s = c.jump ? "jump" : "node " + c.wait;
	for (size_t i = 0; i < c.run.size(); ++i) s += " " + c.run[i];
	for (size_t i = 0; i < c.items.size(); ++i) s += " | " + c.items[i];
	char tail[48];
	if (c.jump) { snprintf(tail, sizeof(tail), " on=%d side=%d after=%g", c.on, c.side, c.after); s += tail; }
	return s;
}

static int StrafebotAt(const CFakeModel& m, int node)
{
	std::vector<SNode> nodes; std::vector<SNodeState> st;
	BuildNodes(m.Document(), nodes); DeriveStates(m.Document(), nodes, st);
	return node >= 0 && node < (int)st.size() ? st[node].strafebot : -2;
}

static void a_copied_row_keeps_what_the_user_put_into_it()
{
	// Ctrl+D on the jump: the copy has the key for this jump only and the ambient side.
	{
		CFakeModel model(kCopyScript);
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		const std::string jump = CopyOf(model, 2);
		CHECK(jump == "jump moveleft back on=1 side=-1 after=4");
		const SNodeView* row = d.Row(2);
		CHECK(row && row->is_jump && row->strafed && row->jump_side == 0 && row->strafe_ambient == false);     // Task 16: the ambient side (auto) is shown
		d.shell.View().selected_nodes.assign(1, 2);
		d.Idle(1);
		d.Key("kD", true);
		const std::vector<int>& sel = d.shell.View().selected_nodes;
		CHECK(sel.size() == 1);
		const SNodeView* copy = sel.size() == 1 ? d.Row(sel[0]) : 0;
		CHECK(copy && copy->is_jump && copy->strafed && copy->jump_side == 0 && copy->node != 2);
		CHECK(copy && CopyOf(model, copy->node) == jump);
		CHECK(CopyOf(model, 2) == jump);                                     // the original as it was
		if (g_test_fail) printf("%s\n", Text(model).c_str());
	}
	// Ctrl+D on the row the user turned the bot on at: the copy has its own token.
	{
		CFakeModel model(kCopyScript);
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		CHECK(CopyOf(model, 5) == "node waitPH(60) | tas_strafebot 1 | use");
		d.shell.View().selected_nodes.assign(1, 5);
		d.Idle(1);
		d.Key("kD", true);
		CHECK(d.shell.View().selected_nodes == std::vector<int>(1, 6));
		CHECK(CopyOf(model, 6) == "node waitPH(60) | tas_strafebot 1 | use");
	}
	// Copied, the selection moved to the row that turns the bot off, pasted: the copy turns it on.
	{
		CFakeModel model(kCopyScript);
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		d.shell.View().selected_nodes.assign(1, 5);
		d.Idle(1);
		d.Key("kC", true);
		d.shell.View().selected_nodes.assign(1, 6);
		d.Idle(1);
		CHECK(StrafebotAt(model, 6) == 0);
		d.Key("kV", true);
		CHECK(d.shell.View().selected_nodes == std::vector<int>(1, 7));
		CHECK(CopyOf(model, 7) == "node waitPH(60) | tas_strafebot 1 | use");
		CHECK(StrafebotAt(model, 7) == 1);
		// The jump copied and pasted after the timer at the end.
		d.shell.View().selected_nodes.assign(1, 2);
		d.Idle(1);
		d.Key("kC", true);
		const int last = d.shell.Rows()[d.shell.Rows().size() - 1].node;
		d.shell.View().selected_nodes.assign(1, last);
		d.Idle(1);
		d.Key("kV", true);
		const std::vector<int>& sel = d.shell.View().selected_nodes;
		const SNodeView* copy = sel.size() == 1 ? d.Row(sel[0]) : 0;
		CHECK(copy && copy->is_jump && copy->strafed && copy->jump_side == 0);
		CHECK(copy && CopyOf(model, copy->node) == "jump moveleft back on=1 side=-1 after=4");
		if (g_test_fail) printf("%s\n", Text(model).c_str());
	}
}

// ---------------------------------------------------------------------------------------------
// Fix round 3: redo after a cancelled drag, no undo or redo while a group is open
// ---------------------------------------------------------------------------------------------
// The review's probe S1 on a model that cancels as IEditorModel requires: the duplicate is undone, a
// pip drag cancelled by Esc, Ctrl+Y redoes the duplicate with the selection that step had.
static void redo_after_a_cancelled_drag_gives_back_its_selection()
{
	CCountingModel model;
	SDriver d(&model, &g_atlas);
	const int gate = SelectGate35(d);
	d.Key("kD", true);
	const std::string duplicated = Text(model);
	const std::vector<int> copy = d.shell.View().selected_nodes;
	CHECK(gate == 6 && copy == std::vector<int>(1, 7));
	d.Key("kZ", true);
	const std::string base = Text(model);
	CHECK(base != duplicated && d.shell.View().selected_nodes == std::vector<int>(1, gate));
	const int timer = d.RowNodeWith("Timer 100 steps");
	d.shell.View().selected_nodes.assign(1, timer);
	d.Idle(2);
	float x, y; PipOf(d, timer, x, y);
	Press(d, x, y);
	for (int k = 1; k <= 5; ++k) Held(d, x + k * 6.f, y);
	CHECK(Text(model) != base);                                          // the drag changed the timer
	EscHeld(d, x + 36.f, y);
	Held(d, x + 36.f, y, 0, eKeyNone, true);
	d.Idle(2);
	CHECK(Text(model) == base && Settled(model) && model.CanRedo());
	CHECK(d.shell.View().selected_nodes == std::vector<int>(1, timer));
	d.Key("kY", true);
	CHECK(Text(model) == duplicated);                                    // the duplicate comes back, not the drag
	CHECK(d.shell.View().selected_nodes == copy);                        // with the selection of that step
	CHECK(SelectedTitle(d).find("Gate") == 0);
	if (g_test_fail) printf("  selected %s\n", SelectedTitle(d).c_str());
}

// A frame with the left button pressed at (x, y) and a Ctrl key action in it.
static void PressWithCtrlKey(SDriver& d, float x, float y, const char* key)
{
	d.Frame(d.Input(x, y));
	SShellInput in = d.Input(x, y);
	in.ui.down[0] = in.ui.pressed[0] = true;
	in.ui.ctrl = true;
	in.keys_pressed[0] = key; in.keys_pressed_count = 1; in.keys_held[0] = key; in.keys_held_count = 1;
	d.mx = x; d.my = y;
	d.Frame(in);
}

// The shell forwards the session's throws (design 2026-11-27-tas-fire-zoom-prediction, 5.3): their count,
// each record with its flight, and FALSE past the last.
static void shell_forwards_the_throws()
{
	CFakeModel model;
	std::vector<int> selection;
	CShellModel shell;
	shell.Attach(&model, &selection);
	CHECK(shell.ThrowCount() == 0);
	SThrowView v;
	memset(&v.t, 0, sizeof(v.t));
	v.t.kind = kThrowGrenade; strcpy(v.t.section, "grenade_f1"); v.t.index = 120; v.t.fuse_ms = 2500; v.t.force = 25.f;
	SVec a = { 1, 2, 3 }, b = { 4, 2, 3 };
	v.f.points.push_back(a); v.f.points.push_back(b);
	v.f.first_impact = 1; v.f.end_index = 370; v.f.rests = true; v.f.end_pos = b;
	model.throws.push_back(v);
	v.t.kind = kThrowBolt; strcpy(v.t.section, "bolt"); v.t.index = 400; v.f.end_index = 460;
	model.throws.push_back(v);
	CHECK(shell.ThrowCount() == 2);
	SThrowView out;
	CHECK(shell.ThrowAt(0, out) && out.t.kind == kThrowGrenade && strcmp(out.t.section, "grenade_f1") == 0 && out.t.index == 120);
	CHECK(out.f.points.size() == 2 && out.f.points[1].x == 4 && out.f.first_impact == 1 && out.f.end_index == 370 && out.f.rests);
	CHECK(shell.ThrowAt(1, out) && out.t.kind == kThrowBolt && out.t.index == 400 && out.f.end_index == 460);
	CHECK(!shell.ThrowAt(2, out));
}

// No undo or redo while an edit group is open (CShellModel): the step of the open group is not made
// yet. On the model itself, then through the shell: a widget takes its press at the end of the frame
// (CContext::Behave), so a Ctrl+Z in the frame of a press on the dial acts before the dial's group
// opens, and the drag that follows is a step of its own.
static void no_undo_or_redo_while_a_group_is_open()
{
	{
		CCountingModel model;
		std::vector<int> selection(1, 3);
		CShellModel history;
		history.Attach(&model, &selection);
		std::vector<SNode> nodes;
		BuildNodes(model.Document(), nodes);
		const int wait = nodes[nodes.size() - 1].wait_item;               // the timer of 100 steps
		const std::string text0 = Text(model);
		CHECK(history.Apply(MakeEdit(eEditSetValue, wait, 0, 0, 90.f)));
		const std::string text1 = Text(model);
		history.BeginEditGroup();
		CHECK(history.Apply(MakeEdit(eEditSetValue, wait, 0, 0, 80.f)));
		const std::string text2 = Text(model);
		CHECK(!history.CanUndo() && !history.Undo() && !history.Redo());
		CHECK(Text(model) == text2);                                         // the group's change stays
		history.EndEditGroup();
		CHECK(history.CanUndo() && history.Undo() && Text(model) == text1);
		history.BeginEditGroup();                                            // open, nothing changed yet
		CHECK(!history.CanRedo() && !history.Redo() && !history.Undo() && Text(model) == text1);
		history.EndEditGroup();
		CHECK(history.Redo() && Text(model) == text2);
		CHECK(history.Undo() && history.Undo() && Text(model) == text0);
	}
	{
		CCountingModel model;
		SDriver d(&model, &g_atlas);
		const int gate = SelectGate35(d);
		const std::string before = Text(model);
		d.Key("kD", true);
		const std::string duplicated = Text(model);
		CHECK(duplicated != before);
		d.shell.View().selected_nodes.assign(1, gate);
		d.Idle(2);
		const SRect dial = PanelState().ins_dial;
		CHECK(Width(dial) > 0);
		const float cx = (dial.x0 + dial.x1) * 0.5f, cy = (dial.y0 + dial.y1) * 0.5f, radius = (dial.x1 - dial.x0) * 0.3f, kDeg = 3.14159265f / 180.f;
		float a = -35.f * kDeg;
		// The press on the dial with Ctrl+Z in its frame: the undo is an ordinary one.
		PressWithCtrlKey(d, cx + sinf(a) * radius, cy - cosf(a) * radius, "kZ");
		CHECK(Text(model) == before && model.groups_begun == model.groups_ended);
		CHECK(d.shell.InProgress() == eShellBusyWidget);                     // from now on the dial has the press
		for (int k = 1; k <= 4; ++k) { a = (-35.f + k * 3.f) * kDeg; Held(d, cx + sinf(a) * radius, cy - cosf(a) * radius); }
		const std::string turned = Text(model);
		CHECK(turned != before && PanelState().ins_group_open);
		Held(d, cx + sinf(a) * radius, cy - cosf(a) * radius, "kZ", eKeyNone, false, true);    // Ctrl+Z during the drag waits
		CHECK(Text(model) == turned);
		Held(d, cx + sinf(a) * radius, cy - cosf(a) * radius, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Text(model) == turned && Settled(model));
		d.Key("kZ", true);
		CHECK(Text(model) == before);                                        // the dial's step
		d.Key("kY", true);
		CHECK(Text(model) == turned);
		if (g_test_fail) printf("%s\n", Text(model).c_str());
	}
}

// The chips of the row of node (ViewItems, ItemChipText), as one text.
static std::string RowChips(SDriver& d, int node)
{
	const SNodeView* row = d.Row(node);
	if (!row) return "(no row)";
	std::vector<int> items;
	ViewItems(*d.model, *row, items);
	std::string s;
	for (size_t i = 0; i < items.size(); ++i) s += (i ? ", " : "") + ItemChipText(d.model->Document().items[items[i]]);
	return s;
}

// A copied jump carries what its row shows: a yaw in its run, the items of its ground node, its two
// keys for this jump only.
static void a_copied_jump_keeps_the_yaw_of_its_run()
{
	static const char* const kYawJump =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_copy\r\n\r\n"
		"[script_event]\r\ntas_strafebot 0; yaw(-44); +forward\r\n"
		"waitPH(50); +moveleft; yaw(20); +back; +jump; airborne(); -jump; ground(); -moveleft; -back; pitch(5); use; waitPH(4)\r\n"
		"waitPH(60); -forward\r\n";
	CFakeModel model(kYawJump);
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const std::string chips = RowChips(d, 2);
	CHECK(chips == "hold A, yaw 20.000, hold S, release A, release S, pitch 5.000, use");
	CHECK(CopyOf(model, 2) == "jump moveleft yaw(20) back | pitch(5) | use on=0 side=-1 after=4");
	d.shell.View().selected_nodes.assign(1, 2);
	d.Idle(1);
	d.Key("kD", true);
	const std::vector<int>& sel = d.shell.View().selected_nodes;
	const SNodeView* copy = sel.size() == 1 ? d.Row(sel[0]) : 0;
	CHECK(copy && copy->is_jump && copy->node != 2);
	CHECK(copy && RowChips(d, copy->node) == chips);                      // the copy's row shows the same chips
	CHECK(copy && CopyOf(model, copy->node) == CopyOf(model, 2));
	CHECK(RowChips(d, 2) == chips);                                      // the original as it was
	CHECK(CountOf(Text(model), "yaw(20)") == 2 && CountOf(Text(model), "pitch(5)") == 2);
	if (g_test_fail) printf("  copy's chips %s\n%s\n", copy ? RowChips(d, copy->node).c_str() : "-", Text(model).c_str());
}

// A drag's text has the value's three decimals at most: the first run of the log that reads a number within
// 0.01 of want and has at most 3 decimals.
static const STextRun* FindNumberNear(const SDrawLog& log, float want)
{
	for (size_t i = 0; i < log.texts.size(); ++i)
	{
		const std::string& t = log.texts[i].text;
		if (t.empty() || !(isdigit((unsigned char)t[t.size() - 1]))) continue;
		char* end = 0; const double v = strtod(t.c_str(), &end);
		if (end != t.c_str() + t.size() || fabs(v - want) > 0.01) continue;
		const size_t dot = t.find('.');
		if (dot == std::string::npos || t.size() - dot - 1 <= 3) return &log.texts[i];
	}
	return 0;
}

// Task 16 (the play test's P8, P27, P17, P18): a single click on an inspector number field gives it
// the keys (no editor key acts then); Shift held at the press of a click on an outline row adds the
// row even when it is let go before the button; a chip that a committed value adds does not move the
// controls below it; the yaw dial shows its value in a bubble at the pointer while it is dragged.
static void inspector_and_outline_clicks()
{
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		SelectGate35(d);
		const SRect x_field = PanelState().ins_fields[0];
		CHECK(Width(x_field) > 0);
		d.Click(x_field);
		d.Idle(1);
		CHECK(d.shell.Context().KeysTaken());
		const unsigned playhead = model.Playhead();
		const int camera = d.shell.View().camera;
		d.Key("kBACK");                                                    // Stop and return, were it an editor key
		d.Key("k2");                                                       // the follow camera, were it an editor key
		CHECK(model.Playhead() == playhead && d.shell.View().camera == camera);
	}
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		d.Idle(3);
		float x, y, gx, gy;
		CHECK(d.TextAt("Timer 100 steps", d.shell.Rects().outline, x, y));
		CHECK(d.TextAt("Start", d.shell.Rects().outline, gx, gy));
		d.Click(x, y);
		const size_t first = d.shell.View().selected_nodes.size();
		CHECK(first == 1);
		// Shift down with the press, up before the release.
		d.Frame(d.Input(gx, gy));
		SShellInput in = d.Input(gx, gy); in.ui.down[0] = in.ui.pressed[0] = true; in.ui.shift = true;
		d.mx = gx; d.my = gy;
		d.Frame(in);
		in = d.Input(gx, gy); in.ui.released[0] = true; in.ui.shift = false;
		d.Frame(in);
		d.Idle(1);
		CHECK(d.shell.View().selected_nodes.size() == 2);
	}
	{
		CFakeModel model(std::string("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(20)\r\nwaitPH(30)\r\n"));
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		d.shell.View().selected_nodes.assign(1, 2);                          // waitPH(30): nothing when it triggers
		d.Idle(2);
		const SRect keys_before = PanelState().ins_keys[0];
		const SNodeView* row = d.Row(2);
		std::vector<int> items;
		CHECK(row != 0);
		if (row) ViewItems(model, *row, items);
		CHECK(Width(keys_before) > 0 && items.empty());
		// A chip added to the empty list, as a committed value adds one: the key pad stays where it was.
		CHECK(model.Apply(MakeEdit(eEditAddItem, 2, -1, 0, 0.f, "use")));
		d.Idle(2);
		CHECK(PanelState().ins_keys[0].y0 == keys_before.y0);
	}
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		SelectGate35(d);
		const SRect dial = PanelState().ins_dial;
		CHECK(Width(dial) > 0);
		const float cx = (dial.x0 + dial.x1) * 0.5f, cy = (dial.y0 + dial.y1) * 0.5f, radius = (dial.x1 - dial.x0) * 0.3f, kDeg = 3.14159265f / 180.f;
		Press(d, cx + sinf(-35.f * kDeg) * radius, cy - cosf(-35.f * kDeg) * radius);
		const float px = cx + sinf(-20.f * kDeg) * radius, py = cy - cosf(-20.f * kDeg) * radius;
		SShellInput in = d.Input(px, py); in.ui.down[0] = true;
		d.mx = px; d.my = py;
		d.Frame(in);
		const STextRun* bubble = FindNumberNear(d.overlay_log, -20.f);               // the driver logs the overlay of the frame
		CHECK(bubble != 0);
		if (bubble) CHECK(bubble->ink.y1 <= py && bubble->ink.x0 >= px);          // above and to the right of the pointer
		in = d.Input(px, py); in.ui.released[0] = true;
		d.Frame(in);
		d.Idle(2);
		CHECK(FindNumberNear(d.overlay_log, -20.f) == 0);                             // gone with the drag
	}
}

// Task 16 (the play test's P7): a jump placed after the start in the early start takes off a tick
// later, behind a timer the placement adds; elsewhere, and for anything but a jump, nothing changes.
static void start_jump_gets_its_lead()
{
	CFakeModel m(std::string("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(20)\r\n"));
	SViewState view; DefaultViewState(view);
	std::vector<SEdit> edits;
	CHECK(StartJumpEdits(m, view, eElStrafeJump, 0, edits));
	CHECK(edits.size() == 2 && edits[0].kind == eEditInsertNode && edits[0].a == 0 && edits[0].text == "waitPH(1)" && edits[1].kind == eEditInsertJump && edits[1].a == 1);
	CHECK(StartJumpEdits(m, view, eElJump, 0, edits) && StartJumpEdits(m, view, eElJumpChain, 0, edits));
	CHECK(!StartJumpEdits(m, view, eElStrafeJump, 1, edits) && edits.empty());
	CHECK(!StartJumpEdits(m, view, eElGate, 0, edits));
	CHECK(std::string(kStartJumpLeadText).find("start tick") != std::string::npos);
	SDocument doc = m.Document();
	CHECK(StartJumpEdits(m, view, eElStrafeJump, 0, edits));
	for (size_t i = 0; i < edits.size(); ++i) CHECK(ApplyEdit(doc, edits[i]));
	CHECK(WriteScript(doc).find("+forward\r\nwaitPH(1)") != std::string::npos);
	// The normal start: a key pressed on the start tick takes effect, no lead (fix round 1).
	m.info_early_start = false;
	CHECK(!StartJumpEdits(m, view, eElStrafeJump, 0, edits) && edits.empty());
}

// A jump pasted right after the start gets the same lead in the early start, none in the normal start
// (fix round 1 of Task 16: a jump that is written must fire).
static void pasted_start_jump_gets_its_lead()
{
	for (int early = 1; early >= 0; --early)
	{
		CFakeModel model(std::string("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(20); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"));
		model.info_early_start = early != 0;
		SDriver d(&model, &g_atlas);
		d.Idle(2);
		int jump = -1;
		for (size_t i = 0; i < d.shell.Rows().size() && jump < 0; ++i) if (d.shell.Rows()[i].is_jump) jump = d.shell.Rows()[i].node;
		CHECK(jump >= 0);
		d.shell.View().selected_nodes.assign(1, jump);
		d.Idle(1);
		d.Key("kC", true);
		d.shell.View().selected_nodes.assign(1, 0);
		d.Idle(1);
		PanelState().toast_texts.clear();
		d.Key("kV", true);
		const std::string text = Text(model);
		CHECK(CountOf(text, "airborne()") == 2);
		CHECK((text.find("+forward\r\nwaitPH(1)") != std::string::npos) == (early != 0));
		bool told = false;
		for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) told = told || PanelState().toast_texts[i].find("start tick") != std::string::npos;
		CHECK(told == (early != 0));
		// The pasted jump takes off: its airborne() resolves.
		std::vector<SNode> nodes; BuildNodes(model.Document(), nodes);
		std::vector<SJump> jumps; FindJumps(model.Document(), nodes, jumps);
		CHECK(jumps.size() == 2 && model.TokenTick(jumps[0].item_airborne) >= 0);
		if (g_test_fail) { printf("  early %d: %s\n", early, text.c_str()); return; }
	}
}

// B (toggle strafebot) reaches the model with the ambient state, as the inspector's control does (a
// review question of fix round 1 of Task 16: ApplyPanelEdits fills SEdit::d by WithAmbient): on a script
// without strafebot tokens a jump whose state the console decides is made plain, with its state put
// back before the next jump from the ambient value, instead of the edit being refused.
static void toggle_strafebot_passes_the_ambient_state()
{
	CFakeModel model(std::string("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(20); +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"));
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	int jump = -1;
	for (size_t i = 0; i < d.shell.Rows().size() && jump < 0; ++i) if (d.shell.Rows()[i].is_jump) jump = d.shell.Rows()[i].node;
	CHECK(jump >= 0 && d.Row(jump) && d.Row(jump)->strafed && d.Row(jump)->strafe_ambient);
	d.shell.View().selected_nodes.assign(1, jump);
	d.Idle(1);
	const size_t applied = model.applied.size();
	d.Key("kB");
	CHECK(model.applied.size() == applied + 1 && model.applied.back().kind == eEditSetJumpStrafed && model.applied.back().d == model.AmbientStrafebot());
	CHECK(d.Row(jump) && !d.Row(jump)->strafed);
	CHECK(CountOf(Text(model), "tas_strafebot 0") == 1 && CountOf(Text(model), "tas_strafebot 1") == 1);
	// A plain row: eEditSetStrafebot with the ambient state too.
	d.shell.View().selected_nodes.assign(1, 0);
	d.Idle(1);
	d.Key("kB");
	CHECK(model.applied.size() == applied + 2 && model.applied.back().kind == eEditSetStrafebot && model.applied.back().d == model.AmbientStrafebot());
}

// The script of the whole-branch review's probes (area G1a): node 1 is a gate whose values have more
// decimals than its fields show, under a yaw speed in force of 0.35.
static const char* const kReviewGate =
	"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n"
	"[script_event]\r\nyaw(0); yawspeed(0.35); +forward\r\nzone(0.12345, 1.5, 6.54321 | 1, 1.5, 0.1, 37.25, 0); +moveright\r\nwaitPH(50); -forward\r\n";

static void SelectReviewGate(SDriver& d) { d.Idle(5); d.shell.View().selected_nodes.assign(1, 1); d.Idle(4); }

// A click on the gate's yaw field during which the mouse gives one count (0.75 px): the gate keeps
// its yaw and the field takes the keys (G1a-I2).
static void number_field_click_with_one_mouse_count_focuses()
{
	CFakeModel model(kReviewGate);
	SDriver d(&model, &g_atlas);
	SelectReviewGate(d);
	const SRect r = PanelState().ins_fields[5];
	CHECK(Width(r) > 0);
	const float x = floorf((r.x0 + r.x1) * 0.5f), y = floorf((r.y0 + r.y1) * 0.5f);
	const std::string before = Text(model);
	SShellInput in = d.Input(x, y); d.Frame(in);
	in = d.Input(x, y); in.ui.down[0] = in.ui.pressed[0] = true; d.Frame(in);
	in = d.Input(x + 0.75f, y); in.ui.down[0] = true; d.Frame(in);
	in = d.Input(x + 0.75f, y); in.ui.released[0] = true; d.Frame(in);
	d.mx = x + 0.75f; d.my = y; d.Idle(3);
	CHECK(d.shell.Context().KeysTaken());
	CHECK(Text(model) == before);
	if (g_test_fail) printf("%s\n", Text(model).c_str());
}

// Enter plays from the selection also while the pointer rests on a number field; the field does not
// take the focus (G1a-I3, spec X12).
static void enter_plays_with_the_pointer_on_a_number_field()
{
	CFakeModel model(kReviewGate);
	SDriver d(&model, &g_atlas);
	SelectReviewGate(d);
	const SRect r = PanelState().ins_fields[0];
	CHECK(Width(r) > 0);
	d.MoveTo(floorf((r.x0 + r.x1) * 0.5f), floorf((r.y0 + r.y1) * 0.5f));
	d.Idle(2);
	d.Key("kRETURN", false, eKeyEnter);
	d.Idle(2);
	CHECK(model.Playing());
	CHECK(!d.shell.Context().KeysTaken());
}

// The yaw( value of the last yaw call in the text: within 0.01 of want and with at most 3 decimals.
static bool YawNear(const std::string& text, float want)
{
	const size_t at = text.rfind("yaw(");
	if (at == std::string::npos) return false;
	const size_t end = text.find(')', at);
	if (end == std::string::npos) return false;
	const std::string v = text.substr(at + 4, end - at - 4);
	const size_t dot = v.find('.');
	return fabs(atof(v.c_str()) - want) <= 0.01 && (dot == std::string::npos || v.size() - dot - 1 <= 3);
}

// Shift held at the press on the yaw dial and let go during the drag: the release keeps the value the
// dial had while it was held, it does not snap to the angle step (G1a-I4).
static void shift_at_the_press_does_not_snap_the_release()
{
	for (int variant = 0; variant < 2; ++variant)
	{
		CFakeModel model(kReviewGate);
		SDriver d(&model, &g_atlas);
		SelectReviewGate(d);
		const SRect dial = PanelState().ins_dial;
		CHECK(Width(dial) > 0);
		const float cx = floorf((dial.x0 + dial.x1) * 0.5f), cy = floorf((dial.y0 + dial.y1) * 0.5f), radius = Width(dial) * 0.35f, kDeg = 3.14159265f / 180.f;
		float x = cx + sinf(40.f * kDeg) * radius, y = cy - cosf(40.f * kDeg) * radius;
		SShellInput in = d.Input(x, y); d.Frame(in);
		in = d.Input(x, y); in.ui.shift = variant == 0; in.ui.pressed[0] = in.ui.down[0] = true; d.Frame(in);
		in = d.Input(x, y); in.ui.shift = variant == 0; in.ui.down[0] = true; d.Frame(in);
		x = cx + sinf(52.3f * kDeg) * radius; y = cy - cosf(52.3f * kDeg) * radius;
		for (int f = 0; f < 3; ++f) { in = d.Input(x, y); in.ui.down[0] = true; d.Frame(in); }         // Shift is up, the pointer at 52.3 degrees
		const std::string held = Text(model);
		CHECK(YawNear(held, 52.3f));
		in = d.Input(x, y); in.ui.released[0] = true; d.Frame(in);
		d.mx = x; d.my = y; d.Idle(3);
		CHECK(Text(model) == held);
		if (g_test_fail) { printf("  variant %d\n  held: %s\n  after: %s\n", variant, held.c_str(), Text(model).c_str()); return; }
	}
	// A click on a palette tile with Shift at the press and let go before the button still arms the
	// tile to stay (P27 holds for the tiles as well, now that the frame's Shift is the keyboard's).
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	SRect tile;
	CHECK(d.TileRect(eElGate, tile));
	const float tx = floorf((tile.x0 + tile.x1) * 0.5f), ty = floorf((tile.y0 + tile.y1) * 0.5f);
	d.MoveTo(tx, ty);
	SShellInput in = d.Input(tx, ty); in.ui.shift = true; in.ui.pressed[0] = in.ui.down[0] = true; d.Frame(in);
	in = d.Input(tx, ty); in.ui.down[0] = true; d.Frame(in);
	in = d.Input(tx, ty); in.ui.released[0] = true; d.Frame(in);
	d.Idle(1);
	CHECK(d.shell.View().armed_element == eElGate && d.shell.View().armed_sticky);
}

// The world's turn handle and world dial, pressed with Shift, Shift let go during the drag, turned on
// and released: the release keeps the value the drag had while it was held (G1a-I4 for the world
// layer; the review of Task 21 asked for a test, since only the shell's rewrite of Shift broke it).
static bool YawOfRow(const IEditorModel& m, const SNodeView& row, float& out)
{
	std::vector<int> items; ViewItems(m, row, items);
	for (size_t i = 0; i < items.size(); ++i)
	{
		const SItem& it = m.Document().items[items[i]];
		if (it.kind == eItemFunction && it.info.opcode == tasg::opYawAbsolute) { out = it.info.value; return true; }
	}
	return false;
}

// Task 22 (G1b-I1): the yaw keys on the plain row of a node a jump takes off from change the one yaw()
// they added (it stands in front of the take-off run, an item of the jump's row), and the inspector's
// step buttons on that row change the same item.
static void yaw_keys_on_a_gate_with_a_jump_change_one_yaw()
{
	CFakeModel model(std::string("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nyaw(0); +forward\r\n"
		"zone(0, 0.9, 3 | 1, 1.5, 0.1, 0, 0); +moveright; +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(50); -forward\r\n"));
	SDriver d(&model, &g_atlas);
	d.Idle(2);
	const int gate = d.RowNodeWith("Gate");
	CHECK(gate == 1 && d.Row(gate) && d.Row(gate)->reached);
	d.shell.View().selected_nodes.assign(1, gate);
	d.Idle(2);
	for (int k = 0; k < 3; ++k) d.Key("kPERIOD");
	const std::vector<std::string> lines = Lines(Text(model));
	std::string node_line;
	for (size_t i = 0; i < lines.size(); ++i) if (lines[i].find("zone(") == 0) node_line = lines[i];
	CHECK(CountOf(node_line, "yaw(") == 1 && node_line.find("yaw(0.3)") != std::string::npos);
	CHECK(d.shell.View().selected_nodes.size() == 1 && d.shell.View().selected_nodes[0] == gate);
	// The inspector's "+0.1" on the same row steps the same item.
	d.Idle(2);
	const SRect plus = PanelState().ins_yaw_step[2];
	CHECK(Width(plus) > 0);
	d.Click(plus);
	d.Idle(1);
	CHECK(CountOf(Text(model), "yaw(0.4)") == 1 && CountOf(Text(model), "yaw(0.3)") == 0 && CountOf(Text(model), "yaw(") == 2);
	if (g_test_fail) printf("  %s\n", Text(model).c_str());
}

// The fine yaw keys round to three decimals (12.345 + 0.1 is 12.445, not 12.4) and wrap at 180.
static void fine_key_keeps_three_decimals()
{
	const char* const head = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n"
		"[script_event]\r\nyaw(0); +forward\r\nzone(0.12345, 1.5, 6.54321 | 1, 1.5, 0.1, 37.25, 0); +moveright; yaw(";
	const char* const tail = ")\r\nwaitPH(50); -forward\r\n";
	{
		CFakeModel model(std::string(head) + "12.345" + tail);
		SDriver d(&model, &g_atlas);
		SelectReviewGate(d);
		for (int k = 0; k < 3; ++k) d.Key("kPERIOD");
		CHECK(Text(model).find("yaw(12.645)") != std::string::npos);
		if (g_test_fail) printf("  %s\n", Text(model).c_str());
	}
	{
		CFakeModel model(std::string(head) + "-179.95" + tail);
		SDriver d(&model, &g_atlas);
		SelectReviewGate(d);
		d.Key("kCOMMA");
		CHECK(Text(model).find("yaw(179.95)") != std::string::npos);
		if (g_test_fail) printf("  %s\n", Text(model).c_str());
	}
}

// The tile of an element on whichever tab of the palette holds it (the tab is left selected).
static bool TileOnItsTab(SDriver& d, int element, SRect& out)
{
	for (int tab = 0; tab < eTabCount; ++tab)
	{
		d.shell.View().palette_tab = (EElementTab)tab;
		d.Idle(2);
		if (d.TileRect(element, out)) return true;
	}
	return false;
}

static void shift_at_the_press_does_not_snap_a_world_drag()
{
	for (int part = 0; part < 2; ++part)                                  // the turn handle, the world dial
	{
		CFakeModel model;
		SDriver d(&model, &g_atlas);
		float x, y;
		CHECK(GateHandles(d, x, y));
		const int gate = d.RowNodeWith("Gate");
		const SWorldHandles& h = WorldState().handles;
		if (part == 1 && !h.dial)                                         // the gate needs a yaw item for the dial
		{
			CHECK(model.Apply(MakeEdit(eEditAddItem, gate, -1, 0, 0.f, "yaw(-35)")));
			d.Idle(3);
		}
		CHECK(part == 0 || h.dial);
		if (g_test_fail) return;
		const float step = d.shell.View().angle_step;
		const float sx = part == 0 ? h.turn[0] : h.dial_knob[0], sy = part == 0 ? h.turn[1] : h.dial_knob[1];
		const float cx = part == 0 ? h.move[0] : h.dial_center[0], cy = part == 0 ? h.move[1] : h.dial_center[1];
		const float vx = sx - cx, vy = sy - cy;
		d.Frame(d.Input(sx, sy));
		SShellInput in = d.Input(sx, sy); in.ui.down[0] = in.ui.pressed[0] = true; in.ui.shift = true;
		d.mx = sx; d.my = sy;
		d.Frame(in);
		in = d.Input(sx, sy); in.ui.down[0] = true; in.ui.shift = true; d.Frame(in);
		float px = sx, py = sy;
		for (int s = 1; s <= 8; ++s)                                      // Shift is up from here on
		{
			const float a = 0.0937f * s;
			px = cx + vx * cosf(a) - vy * sinf(a); py = cy + vx * sinf(a) + vy * cosf(a);
			Held(d, px, py);
		}
		const std::string held = Text(model);
		float value = 0;
		Held(d, px, py, 0, eKeyNone, true);
		d.Idle(2);
		CHECK(Text(model) == held);
		// The drag did turn, to a value off the angle step (else the test would prove nothing).
		const SNodeView* row = d.Row(gate);
		CHECK(row != 0);
		if (row && part == 1) { CHECK(YawOfRow(model, *row, value)); CHECK(!MultipleOf(value, step)); }
		if (part == 0)
		{
			std::vector<SNode> nodes; BuildNodes(model.Document(), nodes);
			value = model.Document().items[nodes[gate].wait_item].info.zone.yaw_deg;
			CHECK(!MultipleOf(value, step));
		}
		if (g_test_fail) { printf("  part %d value %g step %g\n  held: %s\n  after: %s\n", part, value, step, held.c_str(), Text(model).c_str()); return; }
	}
}

// A press and its release in one frame, with Shift held then and let go before the next frame (where
// the click is reported): the Shift of the press still counts for the click, as it does for a click
// over two frames (fix round 1 of Task 21, the review's first minor finding).
static void shift_of_a_one_frame_click_counts()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	float x, y, gx, gy;
	CHECK(d.TextAt("Timer 100 steps", d.shell.Rects().outline, x, y));
	CHECK(d.TextAt("Start", d.shell.Rects().outline, gx, gy));
	d.Click(x, y);
	CHECK(d.shell.View().selected_nodes.size() == 1);
	d.Frame(d.Input(gx, gy));
	SShellInput in = d.Input(gx, gy); in.ui.pressed[0] = in.ui.released[0] = true; in.ui.shift = true;
	d.mx = gx; d.my = gy;
	d.Frame(in);
	in = d.Input(gx, gy); in.ui.shift = false;
	d.Frame(in);
	d.Idle(1);
	CHECK(d.shell.View().selected_nodes.size() == 2);
	// The Shift of that press does not stay: a later click without Shift selects one row.
	d.Click(x, y);
	CHECK(d.shell.View().selected_nodes.size() == 1);
}

// A session that opens after another starts with no field focused and no scroll offset of the last
// one (G1a-M20).
static void attach_starts_without_focus_or_scroll()
{
	CFakeModel model(kReviewGate);
	SDriver d(&model, &g_atlas);
	SelectReviewGate(d);
	d.Click(PanelState().ins_fields[0]);
	d.Idle(1);
	CHECK(d.shell.Context().KeysTaken());
	d.shell.Context().Toolkit().scroll_y[12345] = 40.f;
	CFakeModel next(kReviewGate);
	d.shell.Attach(&next, &d.world, &d.keys);
	d.model = &next;
	CHECK(d.shell.Context().Toolkit().scroll_y.empty());
	SelectReviewGate(d);
	CHECK(!d.shell.Context().KeysTaken());
}

// Task 22 (G1b-I2): an element whose token the user writes, placed on a row that is not the selected
// one (an armed click on the outline row, a tile dropped on it, an armed click on its pip), selects
// that row and opens the new item's text field; its placeholder is never left unseen in the script.
static void a_free_text_element_placed_elsewhere_opens_its_field()
{
	static const int kElements[3] = { eElConsole, eElInclude, eElYaw };
	static const char* const kWays[3] = { "armed click on the outline row", "tile dropped on the outline row", "armed click on the pip" };
	for (int e = 0; e < 3; ++e)
		for (int way = 0; way < 3; ++way)
		{
			ResetPanelState();
			CFakeModel model(std::string("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nyaw(10); +forward\r\nwaitPH(50)\r\nwaitPH(60)\r\nwaitPH(70); -forward\r\n"));
			SDriver d(&model, &g_atlas);
			d.Idle(2);
			const int target = d.RowNodeWith("Timer 70 steps");
			CHECK(target == 3);
			d.shell.View().selected_nodes.assign(1, 1);
			d.Idle(2);
			const size_t items_before = model.Document().items.size();
			if (way == 0 || way == 2)
			{
				d.shell.View().armed_element = kElements[e];
				d.Idle(1);
				float x = 0, y = 0;
				if (way == 0) CHECK(d.TextAt("Timer 70 steps", d.shell.Rects().outline, x, y));
				else PipOf(d, target, x, y);
				d.Click(x, y);
			}
			else
			{
				SRect tile;
				CHECK(TileOnItsTab(d, kElements[e], tile));
				float x = 0, y = 0;
				CHECK(d.TextAt("Timer 70 steps", d.shell.Rects().outline, x, y));
				d.Drag((tile.x0 + tile.x1) * 0.5f, (tile.y0 + tile.y1) * 0.5f, x, y, 12);
			}
			d.Idle(2);
			CHECK(model.Document().items.size() == items_before + 1);
			CHECK(d.shell.View().selected_nodes.size() == 1 && d.shell.View().selected_nodes[0] == target);
			const int item = PanelState().ins_edit_item;
			CHECK(item >= 0 && item < (int)model.Document().items.size() && ItemIsFreeText(model.Document().items[item]));
			if (g_test_fail) { printf("  element %d, %s: selected %d, field %d\n", kElements[e], kWays[way], d.shell.View().selected_nodes.empty() ? -1 : d.shell.View().selected_nodes[0], item); return; }
		}
}

// Fix round 1 of Task 22 (review G1b-I2): on the plain row of a node a jump takes off from, a yaw
// element goes in front of the take-off run, an item of the jump's row. The placing selects the row
// that shows the new item (the jump's row) and its field stays open; a console element on the same
// row stays on the plain row. By an armed click on the row (selected or not), by a tile dropped on
// the row's inspector and by a palette double click with the row selected.
static void a_free_text_element_on_a_gate_with_a_jump_opens_its_field()
{
	static const int kElements[2] = { eElYaw, eElConsole };
	static const char* const kWays[4] = { "armed click on the unselected row", "armed click on the selected row", "tile dropped on the inspector", "palette double click" };
	for (int e = 0; e < 2; ++e)
		for (int way = 0; way < 4; ++way)
		{
			ResetPanelState();
			CFakeModel model(std::string("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\n+forward\r\n"
				"zone(0, 0.9, 3 | 1, 1.5, 0.1, 0, 0); +moveright; +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(50); -forward\r\n"));
			SDriver d(&model, &g_atlas);
			d.Idle(2);
			const int gate = d.RowNodeWith("Gate");
			int jump = -1;
			for (size_t i = 0; i < d.shell.Rows().size(); ++i) if (d.shell.Rows()[i].is_jump && d.shell.Rows()[i].takeoff_node == gate) jump = d.shell.Rows()[i].node;
			CHECK(gate == 1 && jump >= 0);
			d.shell.View().selected_nodes.assign(1, way == 0 ? 0 : gate);
			d.Idle(2);
			const size_t items_before = model.Document().items.size();
			if (way <= 1)
			{
				d.shell.View().armed_element = kElements[e];
				d.Idle(1);
				float x = 0, y = 0;
				CHECK(d.TextAt("Gate", d.shell.Rects().outline, x, y));
				d.Click(x, y);
			}
			else
			{
				SRect tile;
				CHECK(TileOnItsTab(d, kElements[e], tile));
				if (way == 2)
				{
					const SRect r = d.shell.Rects().inspector;
					CHECK(Width(r) > 0);
					d.Drag((tile.x0 + tile.x1) * 0.5f, (tile.y0 + tile.y1) * 0.5f, (r.x0 + r.x1) * 0.5f, r.y1 - 40.f, 12);
				}
				else
				{
					// Two presses, the second one a double click (the input says so, as the engine's does).
					const float x = floorf((tile.x0 + tile.x1) * 0.5f), y = floorf((tile.y0 + tile.y1) * 0.5f);
					d.MoveTo(x, y);
					for (int press = 0; press < 2; ++press)
					{
						SShellInput in = d.Input(x, y); in.ui.down[0] = in.ui.pressed[0] = true; in.ui.double_click = press == 1; d.Frame(in);
						in = d.Input(x, y); in.ui.released[0] = true; d.Frame(in);
					}
				}
			}
			d.Idle(2);
			CHECK(model.Document().items.size() == items_before + 1);
			const int want = kElements[e] == eElYaw ? jump : gate;
			CHECK(d.shell.View().selected_nodes.size() == 1 && d.shell.View().selected_nodes[0] == want);
			const int item = PanelState().ins_edit_item;
			CHECK(item >= 0 && item < (int)model.Document().items.size() && ItemIsFreeText(model.Document().items[item]));
			if (g_test_fail) { printf("  element %d, %s: selected %d, field item %d\n  %s\n", kElements[e], kWays[way], d.shell.View().selected_nodes.empty() ? -1 : d.shell.View().selected_nodes[0], item, Text(model).c_str()); return; }
		}
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("number_field_click_with_one_mouse_count_focuses", number_field_click_with_one_mouse_count_focuses);
	run("enter_plays_with_the_pointer_on_a_number_field", enter_plays_with_the_pointer_on_a_number_field);
	run("shift_at_the_press_does_not_snap_the_release", shift_at_the_press_does_not_snap_the_release);
	run("shift_at_the_press_does_not_snap_a_world_drag", shift_at_the_press_does_not_snap_a_world_drag);
	run("shift_of_a_one_frame_click_counts", shift_of_a_one_frame_click_counts);
	run("attach_starts_without_focus_or_scroll", attach_starts_without_focus_or_scroll);
	run("yaw_keys_on_a_gate_with_a_jump_change_one_yaw", yaw_keys_on_a_gate_with_a_jump_change_one_yaw);
	run("fine_key_keeps_three_decimals", fine_key_keeps_three_decimals);
	run("a_free_text_element_placed_elsewhere_opens_its_field", a_free_text_element_placed_elsewhere_opens_its_field);
	run("a_free_text_element_on_a_gate_with_a_jump_opens_its_field", a_free_text_element_on_a_gate_with_a_jump_opens_its_field);
	run("redo_after_a_cancelled_drag_gives_back_its_selection", redo_after_a_cancelled_drag_gives_back_its_selection);
	run("no_undo_or_redo_while_a_group_is_open", no_undo_or_redo_while_a_group_is_open);
	run("shell_forwards_the_throws", shell_forwards_the_throws);
	run("a_copied_jump_keeps_the_yaw_of_its_run", a_copied_jump_keeps_the_yaw_of_its_run);
	run("selection_of_a_drag_whose_first_frame_changes_nothing", selection_of_a_drag_whose_first_frame_changes_nothing);
	run("selection_of_two_edits_in_one_frame", selection_of_two_edits_in_one_frame);
	run("selection_of_a_drag_whose_first_edit_is_refused", selection_of_a_drag_whose_first_edit_is_refused);
	run("a_cancelled_drag_leaves_nothing_to_redo", a_cancelled_drag_leaves_nothing_to_redo);
	run("esc_ends_an_inspector_chip_drag", esc_ends_an_inspector_chip_drag);
	run("esc_puts_a_world_dial_back", esc_puts_a_world_dial_back);
	run("esc_puts_an_alt_drag_back", esc_puts_an_alt_drag_back);
	run("work_range_end_is_set_at_a_world_hover", work_range_end_is_set_at_a_world_hover);
	run("a_copied_row_keeps_what_the_user_put_into_it", a_copied_row_keeps_what_the_user_put_into_it);
	run("opening_view_reads_at_once", opening_view_reads_at_once);
	run("no_bound_key_acts_while_typing", no_bound_key_acts_while_typing);
	run("hint_only_while_the_start_holds_no_movement_key", hint_only_while_the_start_holds_no_movement_key);
	run("next_and_previous_node_step_through_rows", next_and_previous_node_step_through_rows);
	run("loop_runs_at_real_time_and_wraps_at_the_path_end", loop_runs_at_real_time_and_wraps_at_the_path_end);
	run("esc_drops_a_dragged_palette_tile_nowhere", esc_drops_a_dragged_palette_tile_nowhere);
	run("esc_cancels_an_outline_row_drag", esc_cancels_an_outline_row_drag);
	run("esc_puts_a_pip_drag_back", esc_puts_a_pip_drag_back);
	run("esc_ends_a_scrub_where_it_began", esc_ends_a_scrub_where_it_began);
	run("esc_puts_the_work_end_flag_back", esc_puts_the_work_end_flag_back);
	run("esc_puts_an_inspector_dial_back", esc_puts_an_inspector_dial_back);
	run("esc_with_another_button_cancels_the_drag", esc_with_another_button_cancels_the_drag);
	run("esc_then_another_button_then_the_release_keeps_the_value", esc_then_another_button_then_the_release_keeps_the_value);
	run("esc_gives_back_every_open_drag", esc_gives_back_every_open_drag);
	run("another_button_during_a_value_drag_starts_nothing", another_button_during_a_value_drag_starts_nothing);
	run("a_drag_ended_from_outside_is_cancelled_whole", a_drag_ended_from_outside_is_cancelled_whole);
	run("a_reload_for_a_tile_drop_cancels_nothing", a_reload_for_a_tile_drop_cancels_nothing);
	run("esc_puts_a_world_gizmo_drag_back", esc_puts_a_world_gizmo_drag_back);
	run("esc_disarms_in_every_camera_mode", esc_disarms_in_every_camera_mode);
	run("keys_wait_while_a_drag_is_in_progress", keys_wait_while_a_drag_is_in_progress);
	run("every_way_out_of_a_drag_closes_its_group", every_way_out_of_a_drag_closes_its_group);
	run("selection_follows_the_rows_through_undo_and_redo", selection_follows_the_rows_through_undo_and_redo);
	run("selection_follows_an_outline_reorder", selection_follows_an_outline_reorder);
	run("work_range_end_is_set_from_the_menu", work_range_end_is_set_from_the_menu);
	run("leaving_with_unsaved_edits_asks_first", leaving_with_unsaved_edits_asks_first);
	run("menu_save_over_reaches_the_model", menu_save_over_reaches_the_model);
	run("export_offers_the_level_name", export_offers_the_level_name);
	run("export_writes_the_script_as_it_is", export_writes_the_script_as_it_is);
	run("export_asks_before_overwriting", export_asks_before_overwriting);
	run("script_text_window_opens_from_the_outline_button", script_text_window_opens_from_the_outline_button);
	run("script_text_refused_save_click_keeps_the_focus", script_text_refused_save_click_keeps_the_focus);
	run("script_text_keeps_crlf_line_ends", script_text_keeps_crlf_line_ends);
	run("script_text_keeps_lf_line_ends", script_text_keeps_lf_line_ends);
	run("script_text_round_trips_cyrillic", script_text_round_trips_cyrillic);
	run("script_text_with_unshowable_characters_is_read_only", script_text_with_unshowable_characters_is_read_only);
	run("script_text_save_applies_one_undo_step", script_text_save_applies_one_undo_step);
	run("script_text_refusal_keeps_the_window_open", script_text_refusal_keeps_the_window_open);
	run("script_text_discard_and_esc", script_text_discard_and_esc);
	run("script_text_holds_the_editor_keys_off", script_text_holds_the_editor_keys_off);
	run("script_text_of_a_read_only_script_cannot_be_saved", script_text_of_a_read_only_script_cannot_be_saved);
	run("export_failure_shows_in_the_panel", export_failure_shows_in_the_panel);
	run("export_typed_name", export_typed_name);
	run("export_cancel_returns_to_the_menu", export_cancel_returns_to_the_menu);
	run("export_keeps_the_editor_keys", export_keeps_the_editor_keys);
	run("the_leave_question_is_a_panel_in_the_middle", the_leave_question_is_a_panel_in_the_middle);
	run("esc_during_a_live_run_shows_its_stop", esc_during_a_live_run_shows_its_stop);
	run("save_and_leave_waits_for_the_verification", save_and_leave_waits_for_the_verification);
	run("bound_keys_do_not_fire_while_typing", bound_keys_do_not_fire_while_typing);
	run("esc_disarms_before_the_menu", esc_disarms_before_the_menu);
	run("console_key_does_nothing_in_the_shell", console_key_does_nothing_in_the_shell);
	run("space_toggles_play", space_toggles_play);
	run("arrows_step", arrows_step);
	run("speed_chip_sets_the_pace_and_starts_nothing", speed_chip_sets_the_pace_and_starts_nothing);
	run("loop_goes_on_after_an_edit", loop_goes_on_after_an_edit);
	run("stop_after_play_from_selection_returns_to_its_tick", stop_after_play_from_selection_returns_to_its_tick);
	run("a_live_run_ends_on_play_or_pause_and_keeps_no_request", a_live_run_ends_on_play_or_pause_and_keeps_no_request);
	run("stop_returns_to_play_start", stop_returns_to_play_start);
	run("loop_restarts_at_selection", loop_restarts_at_selection);
	run("delete_removes_selected_node_and_clears_selection", delete_removes_selected_node_and_clears_selection);
	run("undo_after_drag_restores_everything", undo_after_drag_restores_everything);
	run("drag_is_one_undo_step", drag_is_one_undo_step);
	run("drag_sets_interactive_mode_once", drag_sets_interactive_mode_once);
	run("select_all_and_clear_keep_start", select_all_and_clear_keep_start);
	run("copy_paste_duplicates_node_after_selection", copy_paste_duplicates_node_after_selection);
	run("insert_gate_key_uses_hovered_tick", insert_gate_key_uses_hovered_tick);
	run("a_drop_beyond_the_simulated_part_is_refused", a_drop_beyond_the_simulated_part_is_refused);
	run("placing_past_the_front_is_refused_in_every_way", placing_past_the_front_is_refused_in_every_way);
	run("delete_of_a_split_gate_gives_the_ticks_back", delete_of_a_split_gate_gives_the_ticks_back);
	run("delete_of_a_gate_waits_for_its_ticks", delete_of_a_gate_waits_for_its_ticks);
	run("removal_of_a_gate_waits_while_a_text_waits", removal_of_a_gate_waits_while_a_text_waits);
	run("yaw_keys_nudge_selected_node", yaw_keys_nudge_selected_node);
	run("timer_keys_and_pip_count_steps_at_tick_length_2", timer_keys_and_pip_count_steps_at_tick_length_2);
	run("armed_tile_lands_on_outline_row", armed_tile_lands_on_outline_row);
	run("armed_tile_lands_on_timeline_tick", armed_tile_lands_on_timeline_tick);
	run("palette_drop_on_timeline_and_outline", palette_drop_on_timeline_and_outline);
	run("empty_script_shows_hint_and_selects_start", empty_script_shows_hint_and_selects_start);
	run("liftexit_opens_as_one_row", liftexit_opens_as_one_row);
	run("speed_gate_opens_as_one_row", speed_gate_opens_as_one_row);
	run("liftprimerfast_opens_as_one_row", liftprimerfast_opens_as_one_row);
	run("liftturn_opens_as_one_row", liftturn_opens_as_one_row);
	run("lazy_liftaccel_opens_as_one_row", lazy_liftaccel_opens_as_one_row);
	run("lift_rows_select_and_draw", lift_rows_select_and_draw);
	run("opening_glides_from_the_eyes_to_follow", opening_glides_from_the_eyes_to_follow);
	run("ideal_session", ideal_session);
	run("start_jump_gets_its_lead", start_jump_gets_its_lead);
	run("pasted_start_jump_gets_its_lead", pasted_start_jump_gets_its_lead);
	run("toggle_strafebot_passes_the_ambient_state", toggle_strafebot_passes_the_ambient_state);
	run("inspector_and_outline_clicks", inspector_and_outline_clicks);
	run("settings_page_opens_from_the_menu", settings_page_opens_from_the_menu);
	run("prediction_mode_in_the_menu", prediction_mode_in_the_menu);
	run("run_live_past_an_item_advances", run_live_past_an_item_advances);
	run("run_live_past_an_item_advances_to_the_next_node", run_live_past_an_item_advances_to_the_next_node);
	run("snapping_uses_the_steps_of_the_settings", snapping_uses_the_steps_of_the_settings);
	return finish();
}
