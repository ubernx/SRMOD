// Standalone unit test of the conversion of plan 3 Task 24 (spec 11.4, X17; not part of any vcxproj): a
// gate becomes a timer that resolves on the gate's tick, a timer becomes a gate where the actor is on
// the timer's tick; one edit, one undo step; nothing else in the script changes its tick and the path
// stays the path (its hash). The inspector's Convert button does the same. Build:
//   build_test.bat tas_convert_test      (writes intermediate\tas_tests_bin\tas_convert_test.exe)
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "../TASScriptGrammar.h"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdTimelineMath.inl"
#include "core/TasEdElements.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasEdLayout.inl"
#include "ui/TasEdInspector.inl"
#include "tas_fake_model.h"
#include "tas_test_util.h"

using namespace tased;
using namespace tased::ui;
using namespace tas_test;

static SAtlas g_atlas;

// The path's hash (the trace fields of every sample) and the tick of every node.
static unsigned PathHash(const IEditorModel& m)
{
	CPath p;
	for (size_t i = 0; i < m.SampleCount(); ++i) p.Push(m.Sample(i));
	return p.Hash();
}

static std::vector<int> NodeTicks(const IEditorModel& m)
{
	std::vector<SNode> nodes;
	BuildNodes(m.Document(), nodes);
	std::vector<int> ticks;
	for (size_t k = 1; k < nodes.size(); ++k) ticks.push_back(nodes[k].wait_item >= 0 ? m.TokenTick(nodes[k].wait_item) : -2);
	return ticks;
}

static int NodeWithWait(const IEditorModel& m, const char* token_start)
{
	std::vector<SNode> nodes;
	BuildNodes(m.Document(), nodes);
	for (size_t k = 1; k < nodes.size(); ++k)
	{
		const int w = nodes[k].wait_item;
		if (w >= 0 && m.Document().items[w].info.text.compare(0, strlen(token_start), token_start) == 0) return (int)k;
	}
	return -1;
}

static std::string WaitText(const IEditorModel& m, int node)
{
	std::vector<SNode> nodes;
	BuildNodes(m.Document(), nodes);
	return node > 0 && node < (int)nodes.size() && nodes[node].wait_item >= 0 ? m.Document().items[nodes[node].wait_item].info.text : std::string();
}

static void gate_becomes_a_timer_on_its_tick()
{
	CFakeModel m;
	const unsigned hash = PathHash(m);
	const std::vector<int> ticks = NodeTicks(m);
	const std::string before = WriteScript(m.Document());
	const int gate = NodeWithWait(m, "zone(");
	CHECK(gate > 0);
	SEdit e; std::string why;
	CHECK(ConvertWaitEdit(m, gate, e, why));
	CHECK(e.kind == eEditSetItem);
	CHECK(m.Apply(e));
	const std::string after = WaitText(m, gate);
	CHECK(after.compare(0, 7, "waitPH(") == 0);
	CHECK(NodeTicks(m) == ticks);                                    // nothing changes its tick
	CHECK(PathHash(m) == hash);                                      // the path is the path
	// One undo step gives the gate back, byte for byte; redo the timer.
	CHECK(m.Undo());
	CHECK(WriteScript(m.Document()) == before);
	CHECK(m.Redo());
	CHECK(WaitText(m, gate) == after);
	// And the way back: the timer becomes a gate on the same tick, and the path stays the same.
	CHECK(ConvertWaitEdit(m, gate, e, why));
	CHECK(e.text.compare(0, 5, "zone(") == 0);
	CHECK(m.Apply(e));
	CHECK(NodeTicks(m) == ticks);
	CHECK(PathHash(m) == hash);
}

static void timer_becomes_a_gate_where_the_actor_is()
{
	CFakeModel m;
	const unsigned hash = PathHash(m);
	const std::vector<int> ticks = NodeTicks(m);
	const int timer = NodeWithWait(m, "waitPH(16)");
	CHECK(timer > 0);
	if (timer <= 0) return;
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	const int tick = m.TokenTick(nodes[timer].wait_item);
	SEdit e; std::string why;
	CHECK(ConvertWaitEdit(m, timer, e, why));
	CHECK(e.text.compare(0, 5, "zone(") == 0);
	// The gate stands where the actor is on that tick: its centre within a metre of that sample.
	tasg::SZone z;
	CHECK(tasg::ParseZoneText(e.text, z));
	const SSample& s = m.Sample((size_t)tick);
	const float dx = z.center.x - s.pos[0], dz = z.center.z - s.pos[2];
	CHECK(sqrtf(dx * dx + dz * dz) < 1.f);
	CHECK(m.Apply(e));
	CHECK(m.TokenTick(nodes[timer].wait_item) == tick);
	CHECK(NodeTicks(m) == ticks);
	CHECK(PathHash(m) == hash);
	// Back to a timer: the count of the timer it was.
	CHECK(ConvertWaitEdit(m, timer, e, why));
	CHECK(e.text == "waitPH(16)");
}

static void what_does_not_convert_says_why()
{
	CFakeModel m;
	SEdit e; std::string why;
	CHECK(!ConvertWaitEdit(m, 0, e, why) && !why.empty());                   // the start
	// A wait of a jump (its airborne(), its ground(), its wait after landing).
	std::vector<SNode> nodes; std::vector<SJump> jumps;
	BuildNodes(m.Document(), nodes); FindJumps(m.Document(), nodes, jumps);
	CHECK(!jumps.empty());
	if (!jumps.empty())
	{
		why.clear();
		CHECK(!ConvertWaitEdit(m, jumps[0].node_last, e, why) && why == "a wait of a jump does not convert");
	}
	// A timer whose tick the prediction does not reach.
	CFakeModel stalled("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = tas_x\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\nzone(900, 0.9, 900 | 1, 1, 0.1, 0, 0)\r\nwaitPH(5)\r\n");
	const int last = NodeWithWait(stalled, "waitPH(5)");
	CHECK(last > 0);
	why.clear();
	CHECK(!ConvertWaitEdit(stalled, last, e, why) && !why.empty());
	// A timer while the actor stands still: no gate can resolve on its tick.
	CFakeModel still("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = tas_x\r\n\r\n[script_event]\r\nwaitPH(10)\r\nwaitPH(5)\r\n");
	const int idle = NodeWithWait(still, "waitPH(5)");
	why.clear();
	CHECK(idle > 0 && !ConvertWaitEdit(still, idle, e, why) && why.find("does not move") != std::string::npos);
}

// Q3 of play test 2: a gate followed by a strafed jump: gate to timer to gate gives the first text back
// and every tick stays. The timer before a jump is not a wait of that jump. Two forms: the jump's run
// stands in the gate's own node, and the jump takes off in the node after it.
static void convert_round_trip_before_a_jump(bool jump_in_the_gates_node)
{
	const std::string head = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_x\r\n\r\n[script_event]\r\n";
	CFakeModel m(head + "tas_strafebot 0; +forward\r\nwaitPH(44)" + (jump_in_the_gates_node ? "; +jump; airborne(); -jump; ground(); waitPH(4)\r\n" : "\r\nwaitPH(13); +jump; airborne(); -jump; ground(); waitPH(4)\r\n") + "waitPH(20)\r\n");
	std::vector<SNode> nodes; std::vector<SJump> jumps;
	BuildNodes(m.Document(), nodes); FindJumps(m.Document(), nodes, jumps);
	CHECK(jumps.size() == 1);
	if (jumps.empty()) return;
	std::string error;
	CHECK(m.Apply(MakeEdit(eEditSetJumpStrafed, jumps[0].node, 1, 2, 0.f, "", 0), &error));
	fake_detail::timer_to_gate(m, nodes[1].wait_item);
	const std::string first = WriteScript(m.Document());
	const std::vector<int> ticks = NodeTicks(m);
	const unsigned hash = PathHash(m);
	const int gate = NodeWithWait(m, "zone(");
	CHECK(gate == 1);
	if (gate <= 0) return;
	SEdit e; std::string why;
	CHECK(ConvertWaitEdit(m, gate, e, why));
	CHECK(m.Apply(e));
	CHECK(WaitText(m, gate).compare(0, 7, "waitPH(") == 0);
	CHECK(NodeTicks(m) == ticks);
	why.clear();
	const bool back = ConvertWaitEdit(m, gate, e, why);
	if (!back) printf("  refused: %s\n", why.c_str());
	CHECK(back);
	if (back) CHECK(m.Apply(e));
	CHECK(NodeTicks(m) == ticks);
	CHECK(PathHash(m) == hash);
	CHECK(WaitText(m, gate).compare(0, 5, "zone(") == 0);
	// the first text back, byte for byte, when the gate is written the way it was (the conversion writes its own zone text)
	CHECK(m.Undo() && m.Undo() && WriteScript(m.Document()) == first);
}

static void gate_before_a_jump_converts_both_ways()
{
	convert_round_trip_before_a_jump(false);
	convert_round_trip_before_a_jump(true);
}

// The inspector's Convert button: on a gate "Convert to timer", on a timer "Convert to gate"; one click converts.
// The gate's button has no row of its own: it stands at the left end of the label row, under the caption of the strafebot switch and clear of its segments (the gate fits its panel).
static void inspector_convert_button()
{
	CFakeModel m;
	ResetPanelState();
	SViewState view; DefaultViewState(view);
	std::vector<SNodeView> rows;
	CContext c;
	const int gate = NodeWithWait(m, "zone(");
	view.selected_nodes.assign(1, gate);
	const SRect r = MakeRect(1568, 56, 340, 782);
	SDragPayload drag; memset(&drag, 0, sizeof(drag)); drag.element_id = -1;
	SRect button = MakeRect(0, 0, 0, 0);
	for (int frame = 0; frame < 5; ++frame)
	{
		const float x = (button.x0 + button.x1) * 0.5f, y = (button.y0 + button.y1) * 0.5f;
		SInput in = MakeInput(frame == 0 ? 5 : x, frame == 0 ? 5 : y, 1 + frame * 0.05);
		if (frame == 2) Press(in);
		if (frame == 3) Hold(in);
		if (frame == 4) Release(in);
		BuildNodeViews(m, rows);
		c.BeginFrame(in, &g_atlas);
		SFrameContext f = { &c, &m, &view, &rows };
		InspectorPanel(f, r, &drag);
		c.EndFrame();
		if (frame == 0)
		{
			button = PanelState().ins_convert;
			const SRect label = PanelState().ins_label;
			CHECK(Width(button) > 0 && Width(label) > 0);
			CHECK(button.y0 == label.y0 && button.x1 <= label.x0 && label.x1 <= r.x1 && button.x0 < label.x0);
			// The button starts at the left end of the row, so that its middle (where a click aims) is under the caption of the switch row.
			CHECK(button.x0 < PanelState().ins_strafebot.x0 && (button.x0 + button.x1) * 0.5f <= PanelState().ins_strafebot.x0);
		}
	}
	CHECK(WaitText(m, gate).compare(0, 7, "waitPH(") == 0);
	CHECK(m.CanUndo());
}

// One click on the Convert button of the selected node's inspector; the toast the click made ("" none).
static std::string ClickConvertButton(CFakeModel& m, int node)
{
	ResetPanelState();
	SViewState view; DefaultViewState(view);
	std::vector<SNodeView> rows;
	CContext c;
	view.selected_nodes.assign(1, node);
	const SRect r = MakeRect(1568, 56, 340, 782);
	SDragPayload drag; memset(&drag, 0, sizeof(drag)); drag.element_id = -1;
	SRect button = MakeRect(0, 0, 0, 0);
	std::string toast, text; int kind = 0;
	while (m.TakeToast(text, kind)) {}
	for (int frame = 0; frame < 5; ++frame)
	{
		const float x = (button.x0 + button.x1) * 0.5f, y = (button.y0 + button.y1) * 0.5f;
		SInput in = MakeInput(frame == 0 ? 5 : x, frame == 0 ? 5 : y, 1 + frame * 0.05);
		if (frame == 2) Press(in);
		if (frame == 3) Hold(in);
		if (frame == 4) Release(in);
		BuildNodeViews(m, rows);
		c.BeginFrame(in, &g_atlas);
		SFrameContext f = { &c, &m, &view, &rows };
		InspectorPanel(f, r, &drag);
		c.EndFrame();
		if (frame == 0) button = PanelState().ins_convert;
	}
	CHECK(Width(button) > 0);
	while (m.TakeToast(text, kind)) toast += text + "|";
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) toast += PanelState().toast_texts[i] + "|";
	return toast;
}

// Q3 of play test 2 through the button: a gate before a jump becomes a timer and the timer a gate again.
static void convert_button_round_trip_before_a_jump()
{
	const std::string head = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_x\r\n\r\n[script_event]\r\n";
	CFakeModel m(head + "tas_strafebot 0; +forward\r\nwaitPH(44)\r\n+jump; airborne(); -jump; ground(); waitPH(4)\r\n+jump; airborne(); -jump; ground(); waitPH(20)\r\n");
	std::vector<SNode> nodes; std::vector<SJump> jumps;
	BuildNodes(m.Document(), nodes); FindJumps(m.Document(), nodes, jumps);
	CHECK(jumps.size() == 2);
	if (jumps.size() != 2) return;
	std::string error;
	CHECK(m.Apply(MakeEdit(eEditSetJumpStrafed, jumps[0].node, 1, 2, 0.f, "", 0), &error));
	fake_detail::timer_to_gate(m, nodes[1].wait_item);
	const std::vector<int> ticks = NodeTicks(m);
	std::string toast = ClickConvertButton(m, 1);
	CHECK(WaitText(m, 1).compare(0, 7, "waitPH(") == 0);
	CHECK(NodeTicks(m) == ticks);
	toast = ClickConvertButton(m, 1);
	if (WaitText(m, 1).compare(0, 5, "zone(") != 0) printf("  the timer stays a timer; toast: [%s]\n", toast.c_str());
	CHECK(WaitText(m, 1).compare(0, 5, "zone(") == 0);
	CHECK(NodeTicks(m) == ticks);
}

// A refusal of the button says why in a toast, and the function that refuses returns the reason for it.
static void convert_refusal_shows_the_reason()
{
	CFakeModel still("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_x\r\n\r\n[script_event]\r\nwaitPH(10)\r\nwaitPH(5)\r\n");
	const int idle = NodeWithWait(still, "waitPH(5)");
	SEdit e; std::string why;
	CHECK(idle > 0 && !ConvertWaitEdit(still, idle, e, why) && !why.empty());
	const std::string toast = ClickConvertButton(still, idle);
	if (toast.find("Cannot convert: " + why) == std::string::npos) printf("  toast: [%s] why [%s]\n", toast.c_str(), why.c_str());
	CHECK(toast.find("Cannot convert: " + why) != std::string::npos);
	CHECK(PanelState().toast_stay.size() == 1 && PanelState().toast_stay[0] == kToastErrorSeconds);        // it stays as long as an error
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("gate_becomes_a_timer_on_its_tick", gate_becomes_a_timer_on_its_tick);
	run("timer_becomes_a_gate_where_the_actor_is", timer_becomes_a_gate_where_the_actor_is);
	run("what_does_not_convert_says_why", what_does_not_convert_says_why);
	run("gate_before_a_jump_converts_both_ways", gate_before_a_jump_converts_both_ways);
	run("inspector_convert_button", inspector_convert_button);
	run("convert_button_round_trip_before_a_jump", convert_button_round_trip_before_a_jump);
	run("convert_refusal_shows_the_reason", convert_refusal_shows_the_reason);
	return finish();
}
