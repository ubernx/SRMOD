// Standalone unit test of the TAS editor's palette elements, inspector and palette panel (not part
// of any vcxproj). Build:
//   build_test.bat tas_inspector_test      (writes intermediate\tas_tests_bin\tas_inspector_test.exe)
// The element tests work on documents; the panel tests drive a context with synthetic input over
// the fake atlas of tas_test_util.h and the fake model of tas_fake_model.h. The last line of a
// passing run is "all ok".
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
#include "core/TasEdElements.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasEdLayout.inl"
#include "ui/TasEdInspector.inl"
#include "ui/TasEdPalette.inl"
#include "ui/TasUiAtlas.inl"
#include "ui/TasUiGdiFont.inl"          // last: it brings <windows.h> and its macros
#include "tas_fake_model.h"
#include "tas_test_util.h"
#include "tas_real_atlas.h"

using namespace tased;
using namespace tased::ui;
using namespace tas_test;

static SAtlas g_atlas;

// node 0: yaw(0); node 1: a timer that presses D; node 2: a timer with a jump (nodes 3, 4 airborne
// and ground, node 5 its wait after landing); node 6: a gate.
static const char* const kScript =
	"[script_stats]\r\n"
	"script_type = level\r\n"
	"level_name = l05_bar\r\n"
	"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\n"
	"save_name = tas_test\r\n"
	"\r\n"
	"[script_event]\r\n"
	"yaw(0); +autosprint\r\n"
	"waitPH(50); +moveright\r\n"
	"waitPH(20); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"
	"zone(0, 1, 5 | 2, 3, 0.2, 0, 0)\r\n";

static SDocument Doc(const char* text = kScript)
{
	SDocument doc;
	ParseScript(text, "test", doc);
	return doc;
}

static int NodeCount(const SDocument& doc) { std::vector<SNode> nodes; BuildNodes(doc, nodes); return (int)nodes.size(); }

static std::string WaitText(const SDocument& doc, int node)
{
	std::vector<SNode> nodes; BuildNodes(doc, nodes);
	if (node < 0 || node >= (int)nodes.size() || nodes[node].wait_item < 0) return "";
	return doc.items[nodes[node].wait_item].info.text;
}

static unsigned HoldsAfter(const SDocument& doc, int node)
{
	std::vector<SNode> nodes; BuildNodes(doc, nodes);
	std::vector<SNodeState> states; DeriveStates(doc, nodes, states);
	return node >= 0 && node < (int)states.size() ? states[node].holds : 0u;
}

static bool ApplyAll(SDocument& doc, const std::vector<SEdit>& edits)
{
	for (size_t i = 0; i < edits.size(); ++i)
	{
		std::string error;
		if (!ApplyEdit(doc, edits[i], &error)) { printf("  edit %d refused: %s\n", (int)i, error.c_str()); return false; }
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// Elements
// ---------------------------------------------------------------------------------------------
static void elements_cover_the_language()
{
	const SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	std::vector<int> produced;
	for (int i = 0; i < ElementCount(); ++i)
	{
		const SElement& e = Element(i);
		CHECK(e.id == i && e.label && *e.label && e.tab >= 0 && e.tab < eTabCount);
		std::vector<SEdit> edits;
		ElementEditsOnNode(e.id, doc, 1, view, 1, edits);
		for (size_t k = 0; k < edits.size(); ++k)
		{
			if (edits[k].kind == eEditSetHold) produced.push_back(edits[k].b);
			else if (!edits[k].text.empty() && edits[k].kind != eEditSetEditorValue && edits[k].kind != eEditInsertJump)
			{
				const tasg::STokenInfo info = tasg::Classify(edits[k].text);
				CHECK(info.kind != tasg::eTokDropped);
				produced.push_back(info.opcode);
			}
		}
	}
	std::vector<int> wanted;
	for (int op = tasg::opHoldCrouch; op <= tasg::opHoldAutosprint; ++op) wanted.push_back(op);
	for (int op = tasg::opTriggerInventory; op <= tasg::opTriggerMouse2Click; ++op) wanted.push_back(op);
	for (int op = tasg::opWaitPH; op <= tasg::opWaitZone; ++op) wanted.push_back(op);
	for (size_t w = 0; w < wanted.size(); ++w)
	{
		bool found = false;
		for (size_t p = 0; p < produced.size(); ++p) if (produced[p] == wanted[w]) found = true;
		if (!found) printf("  opcode %d is produced by no element\n", wanted[w]);
		CHECK(found);
	}
	// The palette marks what ends prediction (spec 7.6).
	// No pulse ends a frozen run any more (design 2026-11-25-tas-pulses-keep-prediction, 2), nor do the holds of fire and zoom
	// (design 2026-11-27-tas-fire-zoom-prediction, 2); the wait for a loading stage, consoles and includes still do.
	CHECK(!Element(eElUse).ends_prediction);
	for (int id = 0; id < eElementIdCount; ++id)
		if (Element(id).tab == eTabPulses && Element(id).ends_prediction) { printf("  pulse element %d ends the prediction\n", id); CHECK(false); }
	CHECK(!Element(eElFire).ends_prediction && !Element(eElZoom).ends_prediction);
	CHECK(Element(eElLoadingStage).ends_prediction && Element(eElConsole).ends_prediction && Element(eElInclude).ends_prediction);
	CHECK(!Element(eElForward).ends_prediction && !Element(eElPulseJump).ends_prediction && !Element(eElGate).ends_prediction && !Element(eElTrail).ends_prediction);
	CHECK(!Element(eElCursorX).ends_prediction && !Element(eElCursorY).ends_prediction);
	CHECK(eElQuickHardLoad == eElTrail + 1 && eElSplit == eElQuickHardLoad + 1);
	CHECK(Element(eElQuickHardLoad).tab == eTabConsole && Element(eElQuickHardLoad).ends_prediction && !strcmp(Element(eElQuickHardLoad).label, "Quick hard load"));
	CHECK(ElementTokenText(eElQuickHardLoad) == "quickhardload" && tasg::Classify("quickhardload").opcode == tasg::opConsoleCommand);
	CHECK(!Element(eElTimeAccel).ends_prediction && !Element(eElTimeDecel).ends_prediction);
	// The Macros and Measure tabs of X6 and X15.
	CHECK(Element(eElJump).tab == eTabMacros && Element(eElStrafeJump).tab == eTabMacros && Element(eElJumpChain).tab == eTabMacros && Element(eElInclude).tab == eTabMacros);
	CHECK(Element(eElSplit).tab == eTabMeasure && Element(eElReference).tab == eTabMeasure && Element(eElRuler).tab == eTabMeasure);
}

static void element_on_node_edits()
{
	const SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	std::vector<SEdit> edits;

	// Forward on a node without it: one hold on.
	ElementEditsOnNode(eElForward, doc, 1, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditSetHold && edits[0].a == 1 && edits[0].b == tasg::opHoldForward && edits[0].c == 1);
	// Right is held from node 1 on: the element releases it.
	ElementEditsOnNode(eElMoveRight, doc, 1, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditSetHold && edits[0].c == 0);

	// Gate on a node: a gate node after it, its own wait stays.
	ElementEditsOnNode(eElGate, doc, 1, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditInsertNode && edits[0].a == 1);
	{
		SDocument copy = doc;
		CHECK(ApplyAll(copy, edits));
		CHECK(NodeCount(copy) == NodeCount(doc) + 1);
		CHECK(WaitText(copy, 1) == "waitPH(50)");
		CHECK(tasg::Classify(WaitText(copy, 2)).opcode == tasg::opWaitZone);
	}

	// Strafe jump with the strip set to W+D, right, this jump only.
	view.jump_keys = 3; view.jump_side = 2; view.jump_keys_this_jump_only = true;
	ElementEditsOnNode(eElStrafeJump, doc, 1, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditInsertJump && edits[0].a == 1 && edits[0].b == 1 && edits[0].c == 2 && edits[0].text == "!forward moveright" && edits[0].d == 1);
	{ SDocument copy = doc; CHECK(ApplyAll(copy, edits)); }

	// A plain jump from here on with A, and a chain of three.
	view.jump_keys = 4; view.jump_keys_this_jump_only = false;
	ElementEditsOnNode(eElJump, doc, 1, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditInsertJump && edits[0].b == 0 && edits[0].text == "moveleft" && edits[0].value == 4.f);
	ElementEditsOnNode(eElJumpChain, doc, 1, view, 1, edits);
	CHECK((int)edits.size() == kJumpChainLength + 1);                // the jumps and the scratch wait's removal
	{
		SDocument copy = doc;
		CHECK(ApplyAll(copy, edits));
		std::vector<SNode> nodes; std::vector<SJump> jumps; BuildNodes(copy, nodes); FindJumps(copy, nodes, jumps);
		CHECK((int)jumps.size() == 1 + kJumpChainLength);
	}

	// On a jump row (its airborne node 3): a key goes to the take-off node, a trigger after the jump.
	ElementEditsOnNode(eElForward, doc, 3, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditSetHold && edits[0].a == 2);
	ElementEditsOnNode(eElTimerSteps, doc, 3, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditInsertNode && edits[0].a == 3);
	{
		SDocument copy = doc;
		CHECK(ApplyAll(copy, edits));
		std::vector<SNode> nodes; std::vector<SJump> jumps; BuildNodes(copy, nodes); FindJumps(copy, nodes, jumps);
		CHECK(jumps.size() == 1 && jumps[0].node == 2);
	}

	// The strafebot elements pass the ambient state.
	ElementEditsOnNode(eElStrafebotOn, doc, 1, view, 3, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditSetStrafebot && edits[0].b == 1 && edits[0].d == 3);
	// A pulse and a function are added to the node.
	ElementEditsOnNode(eElUse, doc, 1, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditAddItem && edits[0].a == 1 && edits[0].text == "use");
}

static void element_in_world_edits()
{
	const SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	std::vector<SEdit> edits;
	const float pos[3] = { 1.f, 2.f, 3.f };
	ElementEditsInWorld(eElGate, doc, 1, pos, 30.f, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditInsertNode && edits[0].a == 1);
	CHECK(edits.size() == 1 && edits[0].text == "zone(1, 2, 3 | 1, 1.5, 0.1, -30, 0)");

	// Other elements: a new gate there with the element on it.
	ElementEditsInWorld(eElForward, doc, 1, pos, 0.f, view, 1, edits);
	CHECK(edits.size() == 2 && edits[0].kind == eEditInsertNode && edits[1].kind == eEditSetHold && edits[1].a == 2);
	{
		SDocument copy = doc;
		CHECK(ApplyAll(copy, edits));
		CHECK((HoldsAfter(copy, 2) & (1u << (tasg::opHoldForward - 1))) != 0);
	}
	ElementEditsInWorld(eElStrafeJump, doc, 2, pos, 0.f, view, 1, edits);          // after a take-off node: the gate goes before the run
	CHECK(edits.size() == 2 && edits[1].kind == eEditInsertJump);
	{ SDocument copy = doc; CHECK(ApplyAll(copy, edits)); }

	// A trigger other than a gate goes after the node.
	ElementEditsInWorld(eElAirborne, doc, 1, pos, 0.f, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditInsertNode && edits[0].a == 1 && edits[0].text == "airborne()");
}

static void measure_elements_write_editor_values()
{
	SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	std::vector<SEdit> edits;
	const float a[3] = { 1.f, 0.f, 2.f }, b[3] = { 3.5f, 0.f, 4.f };
	ElementEditsInWorld(eElSplit, doc, 1, a, 0.f, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditSetEditorValue && edits[0].text == "split_1=zone(1, 0, 2 | 1, 1.5, 0.1, 0, 0)");    // across the route (fix round 1)
	CHECK(ApplyAll(doc, edits));
	ElementEditsInWorld(eElSplit, doc, 1, b, 0.f, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].text.compare(0, 8, "split_2=") == 0);

	ElementEditsInWorld(eElReference, doc, 1, a, 0.f, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditSetEditorValue && edits[0].text == "reference_path=1,0,2");
	CHECK(ApplyAll(doc, edits));
	ElementEditsInWorld(eElReference, doc, 1, b, 0.f, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].text == "reference_path=1,0,2 | 3.5,0,4");
	CHECK(ApplyAll(doc, edits));
	bool found = false;
	for (size_t i = 0; i < doc.editor.size(); ++i) if (doc.editor[i].first == "reference_path") found = doc.editor[i].second == "1,0,2 | 3.5,0,4";
	CHECK(found);

	ElementEditsInWorld(eElRuler, doc, 1, a, 0.f, view, 1, edits);
	CHECK(edits.empty());
	ElementEditsOnNode(eElRuler, doc, 1, view, 1, edits);
	CHECK(edits.empty());
	// On a gate node a split stands where the gate stands.
	ElementEditsOnNode(eElSplit, doc, 6, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditSetEditorValue && edits[0].text.find("zone(0, 1, 5") != std::string::npos);
}

// ---------------------------------------------------------------------------------------------
// The panels
// ---------------------------------------------------------------------------------------------
struct SRig
{
	CContext c;
	CFakeModel model;
	SViewState view;
	std::vector<SNodeView> nodes;
	SDragPayload drag;
	int double_clicked;
	SRig() : model(kScript), double_clicked(-1) { ResetPanelState(); DefaultViewState(view); drag.active = false; drag.element_id = -1; drag.start_x = drag.start_y = 0; }
	explicit SRig(const char* script) : model(script), double_clicked(-1) { ResetPanelState(); DefaultViewState(view); drag.active = false; drag.element_id = -1; drag.start_x = drag.start_y = 0; }
	void Select(int node) { view.selected_nodes.clear(); view.selected_nodes.push_back(node); }
	static SRect Inspector() { return MakeRect(1568, 56, 340, 782); }
	static SRect Palette() { return MakeRect(12, 850, 1896, 108); }
	void Frame(const SInput& in, bool inspector = true, bool palette = false)
	{
		BuildNodeViews(model, nodes);
		c.BeginFrame(in, &g_atlas);
		SFrameContext f = { &c, &model, &view, &nodes };
		if (palette) PalettePanel(f, Palette(), drag, double_clicked);
		if (inspector) InspectorPanel(f, Inspector(), &drag);
		c.EndFrame();
	}
	// hover, press, hold, release at the centre of r
	void Click(const SRect& r, bool inspector = true, bool palette = false, bool shift = false, double t0 = 1)
	{
		const float x = (r.x0 + r.x1) * 0.5f, y = (r.y0 + r.y1) * 0.5f;
		for (int frame = 0; frame < 4; ++frame)
		{
			SInput in = MakeInput(x, y, t0 + frame * 0.05);
			in.shift = shift;
			if (frame == 1) Press(in);
			if (frame == 2) Hold(in);
			if (frame == 3) Release(in);
			Frame(in, inspector, palette);
		}
	}
};

static int YawItemOf(const SDocument& doc, int node, float* out_value)
{
	std::vector<SNode> nodes; BuildNodes(doc, nodes);
	int found = -1;
	for (int i = nodes[node].first_item; i < nodes[node].end_item; ++i)
		if (doc.items[i].kind == eItemFunction && doc.items[i].info.opcode == tasg::opYawAbsolute) { if (found < 0 && out_value) *out_value = doc.items[i].info.value; found = found < 0 ? i : -2; }
	return found;
}

static void inspector_yaw_buttons()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect plus = PanelState().ins_yaw_step[2];
	CHECK(Width(plus) > 0 && Contains(SRig::Inspector(), plus.x0 + 1, plus.y0 + 1));
	CHECK(YawItemOf(rig.model.Document(), 1, 0) == -1);
	rig.Click(plus);
	float v = 99.f;
	CHECK(YawItemOf(rig.model.Document(), 1, &v) >= 0);                      // a yaw() item was added: the yaw in force (0) plus 0.1
	CHECK(close_to(v, 0.1f));
	rig.Click(plus, true, false, false, 2);
	CHECK(YawItemOf(rig.model.Document(), 1, &v) >= 0 && close_to(v, 0.2f));  // the same item, changed
	rig.Click(PanelState().ins_yaw_step[0], true, false, false, 3);           // -1
	CHECK(YawItemOf(rig.model.Document(), 1, &v) >= 0 && close_to(v, -0.8f));
	// Node 0 has yaw(0): the buttons edit it.
	rig.Select(0);
	rig.Frame(MakeInput(5, 5, 4));
	rig.Click(PanelState().ins_yaw_step[3], true, false, false, 5);           // +1
	CHECK(YawItemOf(rig.model.Document(), 0, &v) >= 0 && close_to(v, 1.f));
}

static void inspector_keypad_toggles()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const unsigned forward = 1u << (tasg::opHoldForward - 1), right = 1u << (tasg::opHoldMoveRight - 1);
	CHECK((HoldsAfter(rig.model.Document(), 1) & forward) == 0);
	rig.Click(PanelState().ins_keys[0]);                                      // W
	CHECK((HoldsAfter(rig.model.Document(), 1) & forward) != 0);
	rig.Click(PanelState().ins_keys[0], true, false, false, 2);
	CHECK((HoldsAfter(rig.model.Document(), 1) & forward) == 0);
	rig.Click(PanelState().ins_keys[3], true, false, false, 3);               // D, held from node 1 on: released
	CHECK((HoldsAfter(rig.model.Document(), 1) & right) == 0);
	// A jump row: the key goes to the take-off node; its jump hold is disabled.
	rig.Select(3);
	rig.Frame(MakeInput(5, 5, 4));
	rig.Click(PanelState().ins_keys[0], true, false, false, 5);
	CHECK((HoldsAfter(rig.model.Document(), 2) & forward) != 0);
	const std::string before = WriteScript(rig.model.Document());
	rig.Click(PanelState().ins_keys[7], true, false, false, 6);               // Jump hold
	CHECK(WriteScript(rig.model.Document()) == before);
}

static void inspector_number_drag_is_one_group()
{
	SRig rig;
	rig.Select(6);                                                            // the gate
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect x_field = PanelState().ins_fields[0];
	CHECK(Width(x_field) > 0);
	const std::string before = WriteScript(rig.model.Document());
	const float x = (x_field.x0 + x_field.x1) * 0.5f, y = (x_field.y0 + x_field.y1) * 0.5f;
	for (int frame = 0; frame < 8; ++frame)
	{
		SInput in = MakeInput(x + (frame >= 2 ? (frame - 1) * 10.f : 0.f), y, 1 + frame * 0.05);
		if (frame == 1) Press(in);
		else if (frame >= 2 && frame < 7) Hold(in);
		else if (frame == 7) Release(in);
		rig.Frame(in);
		if (frame >= 3 && frame < 7) CHECK(rig.model.Interactive());
	}
	rig.Frame(MakeInput(5, 5, 2));
	CHECK(!rig.model.Interactive());
	std::vector<SNode> nodes; BuildNodes(rig.model.Document(), nodes);
	const SItem& wait = rig.model.Document().items[nodes[6].wait_item];
	CHECK(wait.info.zone.center.x > 0.f);
	CHECK(WriteScript(rig.model.Document()) != before);
	CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);                       // one step undoes the whole drag
	CHECK(!rig.model.CanUndo());
}

// A click into a number field and a click elsewhere, nothing typed, sends no edit (the whole-branch
// review's G1a-I1): a gate whose values have more decimals than its fields show, and a node without
// its own yaw speed under a speed in force of 0.35, keep the script byte for byte.
static void untouched_number_fields_send_nothing()
{
	static const char* const kGate =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\nyaw(0); yawspeed(0.35); +forward\r\nzone(0.12345, 1.5, 6.54321 | 1, 1.5, 0.1, 37.25, 0); +moveright\r\nwaitPH(50); -forward\r\n";
	SRig rig(kGate);
	CHECK(!rig.model.Document().read_only);
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const std::string before = WriteScript(rig.model.Document());
	CHECK(before.find("zone(0.12345, 1.5, 6.54321 | 1, 1.5, 0.1, 37.25, 0)") != std::string::npos);
	rig.model.applied.clear();
	const SPanelState s = PanelState();
	std::vector<SRect> fields;
	for (int i = 0; i < 8; ++i) if (Width(s.ins_fields[i]) > 0) fields.push_back(s.ins_fields[i]);
	for (int i = 0; i < 3; ++i) if (Width(s.ins_look[i]) > 0) fields.push_back(s.ins_look[i]);
	CHECK(fields.size() >= 9);                                                // the gate's six or eight, pitch, yaw speed, pitch speed
	for (size_t i = 0; i < fields.size(); ++i)
	{
		const double t0 = 1 + i;
		rig.Click(fields[i], true, false, false, t0);
		CHECK(rig.c.KeysTaken());                                             // the click put the caret in
		rig.Click(MakeRect(4, 4, 2, 2), true, false, false, t0 + 0.5);        // a click elsewhere ends it
		CHECK(!rig.c.KeysTaken());
		CHECK(rig.model.applied.empty());
		CHECK(WriteScript(rig.model.Document()) == before);
		if (g_test_fail) { printf("  field %d: %s\n", (int)i, WriteScript(rig.model.Document()).c_str()); return; }
	}
}

static void trigger_dropped_on_inspector_row_replaces_wait()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect row = PanelState().ins_trigger;
	CHECK(Width(row) > 0 && Height(row) > 0);
	const int nodes_before = NodeCount(rig.model.Document());
	const float x = (row.x0 + row.x1) * 0.5f, y = (row.y0 + row.y1) * 0.5f;
	rig.drag.active = true; rig.drag.element_id = eElTimerMs; rig.drag.start_x = 100; rig.drag.start_y = 900;
	SInput in = MakeInput(x, y, 1); Hold(in);
	rig.Frame(in);
	CHECK(WaitText(rig.model.Document(), 1) == "waitPH(50)");                // nothing until the release
	in = MakeInput(x, y, 1.05); Release(in);
	rig.Frame(in);
	CHECK(tasg::Classify(WaitText(rig.model.Document(), 1)).opcode == tasg::opWaitMS);
	CHECK(NodeCount(rig.model.Document()) == nodes_before);

	// Dropped elsewhere on the inspector, the element is placed on the node (a key toggles).
	rig.drag.element_id = eElForward;
	in = MakeInput(x, SRig::Inspector().y1 - 20, 2); Release(in);
	rig.Frame(in);
	CHECK((HoldsAfter(rig.model.Document(), 1) & (1u << (tasg::opHoldForward - 1))) != 0);
}

static int TileIndex(int element_id)
{
	const SPanelState& s = PanelState();
	for (size_t i = 0; i < s.pal_tile_ids.size(); ++i) if (s.pal_tile_ids[i] == element_id) return (int)i;
	return -1;
}

static void palette_click_and_drag()
{
	SRig rig;
	rig.view.palette_tab = eTabKeys;
	rig.Frame(MakeInput(5, 5, 0.5), false, true);
	const int w = TileIndex(eElForward);
	CHECK(w >= 0);
	if (w < 0) return;
	const SRect tile = PanelState().pal_tile_rects[w];

	// A click arms the tile, Shift-click arms it stickily.
	rig.Click(tile, false, true);
	CHECK(rig.view.armed_element == eElForward && !rig.view.armed_sticky);
	CHECK(!rig.drag.active);
	rig.Click(tile, false, true, true, 2);
	CHECK(rig.view.armed_element == eElForward && rig.view.armed_sticky);
	// Esc disarms.
	{ SInput in = MakeInput(5, 5, 3); Key(in, eKeyEscape); rig.Frame(in, false, true); }
	CHECK(rig.view.armed_element == -1);

	// Pressing and moving more than 6 px starts a drag; it ends the frame after the release.
	const float x = (tile.x0 + tile.x1) * 0.5f, y = (tile.y0 + tile.y1) * 0.5f;
	const float moves[6] = { 0, 0, 4, 20, 120, 120 };
	for (int frame = 0; frame < 6; ++frame)
	{
		SInput in = MakeInput(x, y - moves[frame], 4 + frame * 0.05);
		if (frame == 1) Press(in);
		else if (frame >= 2 && frame < 5) Hold(in);
		else if (frame == 5) Release(in);
		rig.Frame(in, false, true);
		if (frame == 2) CHECK(!rig.drag.active);                      // 4 px: still a press
		if (frame >= 3) CHECK(rig.drag.active && rig.drag.element_id == eElForward);
		if (frame == 3) CHECK(rig.drag.start_x == x && rig.drag.start_y == y);
	}
	rig.Frame(MakeInput(x, y - 120, 5), false, true);
	CHECK(!rig.drag.active);
	CHECK(rig.view.armed_element == -1);                             // a drag does not arm

	// A double click applies the element to the selected node at once.
	rig.Select(1);
	int reported = 0;
	for (int frame = 0; frame < 7; ++frame)
	{
		SInput in = MakeInput(x, y, 6 + frame * 0.05);
		if (frame == 1 || frame == 4) Press(in);
		if (frame == 4) in.double_click = true;
		if (frame == 2 || frame == 5) Hold(in);
		if (frame == 3 || frame == 6) Release(in);
		rig.Frame(in, false, true);
		if (rig.double_clicked == eElForward) ++reported;
		else CHECK(rig.double_clicked == -1);
	}
	CHECK(reported == 1);                                            // reported once, on one frame
	CHECK((HoldsAfter(rig.model.Document(), 1) & (1u << (tasg::opHoldForward - 1))) != 0);
}

// ---------------------------------------------------------------------------------------------
// Fix round 1
// ---------------------------------------------------------------------------------------------
static std::string EventText(const SDocument& doc)
{
	const std::string text = WriteScript(doc);
	const size_t at = text.find("[script_event]\r\n");
	return at == std::string::npos ? text : text.substr(at + 16);
}

// The chain's jumps follow each other: each takes off on the ground node of the one before, and the
// user's own timer after the insertion point stays behind the whole chain.
static void jump_chain_is_contiguous()
{
	const SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	std::vector<SEdit> edits;
	ElementEditsOnNode(eElJumpChain, doc, 1, view, 0, edits);          // ambient off: no strafebot tokens
	SDocument copy = doc;
	CHECK(ApplyAll(copy, edits));
	std::vector<SNode> nodes; std::vector<SJump> jumps; BuildNodes(copy, nodes); FindJumps(copy, nodes, jumps);
	CHECK((int)jumps.size() == 1 + kJumpChainLength);
	if ((int)jumps.size() != 1 + kJumpChainLength) return;
	CHECK(jumps[0].node == 1);
	for (int k = 0; k + 1 < kJumpChainLength; ++k)
	{
		CHECK(jumps[k + 1].node == jumps[k].node + 2);                   // takes off on the landing tick
		CHECK(jumps[k].item_wait_after < 0);
	}
	CHECK(jumps[kJumpChainLength - 1].item_wait_after >= 0);
	const int after = jumps[kJumpChainLength - 1].node_last + 1;
	CHECK(after < (int)nodes.size() && WaitText(copy, after) == "waitPH(20)" && jumps[kJumpChainLength].node == after);
	const std::string want =
		"yaw(0); +autosprint\r\n"
		"waitPH(50); +moveright\r\n"
		"+jump; airborne(); -jump; ground()\r\n"
		"+jump; airborne(); -jump; ground()\r\n"
		"+jump; airborne(); -jump; ground(); waitPH(4)\r\n"
		"waitPH(20); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"
		"zone(0, 1, 5 | 2, 3, 0.2, 0, 0)\r\n";
	const std::string got = EventText(copy);
	if (got != want) printf("  got:\n%s\n", got.c_str());
	CHECK(got == want);
}

// A split placed in the world stands across the route like a gate.
static void split_in_world_stands_like_a_gate()
{
	const SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	std::vector<SEdit> edits, gate;
	const float a[3] = { 1.f, 0.f, 2.f };
	ElementEditsInWorld(eElSplit, doc, 1, a, 30.f, view, 1, edits);
	ElementEditsInWorld(eElGate, doc, 1, a, 30.f, view, 1, gate);
	CHECK(edits.size() == 1 && edits[0].text == "split_1=zone(1, 0, 2 | 1, 1.5, 0.1, -30, 0)");
	CHECK(gate.size() == 1 && edits.size() == 1 && "split_1=" + gate[0].text == edits[0].text);
}

// Forward on a gate row whose jump presses W for that jump only (pressed in its run, released at its
// landing): W becomes a from-here key. The landing release goes, W is lit on the gate row, the jump
// row no longer lists it, and W is still held after the landing. Forward again removes the press.
static void hold_on_plain_row_before_a_run()
{
	SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	view.jump_keys = 3; view.jump_side = 2; view.jump_keys_this_jump_only = true;
	std::vector<SEdit> edits;
	ElementEditsOnNode(eElStrafeJump, doc, 6, view, 1, edits);
	CHECK(ApplyAll(doc, edits));
	const std::string before = EventText(doc);
	CHECK(before.find("ground(); -forward; -moveright") != std::string::npos);
	const unsigned forward = 1u << (tasg::opHoldForward - 1), right = 1u << (tasg::opHoldMoveRight - 1);
	CHECK((RowKeyState(doc, 6).holds & forward) == 0);                         // the jump's own key: not lit on the gate
	ElementEditsOnNode(eElForward, doc, 6, view, 1, edits);
	SDocument on = doc;
	CHECK(ApplyAll(on, edits));
	std::string want = before;
	const size_t cut = want.find("-forward; ");
	if (cut != std::string::npos) want.erase(cut, 10);
	const std::string got = EventText(on);
	if (got != want) printf("  got:\n%s\n  want:\n%s\n", got.c_str(), want.c_str());
	CHECK(got == want);
	CHECK((RowKeyState(on, 6).holds & forward) != 0);                          // lit on the gate row
	std::vector<SNode> nodes; std::vector<SJump> jumps; BuildNodes(on, nodes); FindJumps(on, nodes, jumps);
	CHECK(jumps.size() == 2);
	if (jumps.size() != 2) return;
	CHECK((HoldsAfter(on, jumps[1].node + 2) & forward) != 0 && (HoldsAfter(on, jumps[1].node + 2) & right) == 0);   // held after the landing, D still the jump's
	CFakeModel model(WriteScript(on).c_str());
	std::vector<SNodeView> rows; BuildNodeViews(model, rows);
	bool gate_lists = false, jump_lists = false, jump_lists_d = false;
	for (size_t r = 0; r < rows.size(); ++r)
	{
		std::vector<int> items; ViewItems(model, rows[r], items);
		for (size_t i = 0; i < items.size(); ++i)
		{
			const SItem& it = on.items[items[i]];
			if (it.kind != eItemHold || !it.info.hold_on) continue;
			if (!rows[r].is_jump && rows[r].node == 6 && it.info.opcode == tasg::opHoldForward) gate_lists = true;
			if (rows[r].is_jump && rows[r].takeoff_node == 6 && it.info.opcode == tasg::opHoldForward) jump_lists = true;
			if (rows[r].is_jump && rows[r].takeoff_node == 6 && it.info.opcode == tasg::opHoldMoveRight) jump_lists_d = true;
		}
	}
	CHECK(gate_lists && !jump_lists && jump_lists_d);
	// Off again: the press goes, the jump runs without W; D stays the jump's.
	ElementEditsOnNode(eElForward, on, 6, view, 1, edits);
	SDocument off = on;
	CHECK(ApplyAll(off, edits));
	const std::string text = EventText(off);
	CHECK(text.find("forward") == std::string::npos && text.find("+moveright; +jump") != std::string::npos && text.find("-moveright") != std::string::npos);
	CHECK((RowKeyState(off, 6).holds & forward) == 0);
}

// The key pad on the gate row does the same through the inspector, and a click that cannot change
// the script shows a toast that says why.
static void keypad_from_here_and_no_silent_click()
{
	SRig rig;
	{
		SDocument doc = rig.model.Document();
		SViewState view; DefaultViewState(view);
		view.jump_keys = 1; view.jump_keys_this_jump_only = true;
		std::vector<SEdit> edits; ElementEditsOnNode(eElJump, doc, 6, view, 0, edits);
		for (size_t i = 0; i < edits.size(); ++i) CHECK(rig.model.Apply(edits[i]));
	}
	const std::string before = EventText(rig.model.Document());
	CHECK(before.find("ground(); -forward") != std::string::npos);
	rig.Select(6);
	rig.Frame(MakeInput(5, 5, 0.5));
	PanelState().toast_texts.clear();
	rig.Click(PanelState().ins_keys[0], true, false, false, 1);               // W
	const std::string after = EventText(rig.model.Document());
	CHECK(after != before && after.find("-forward") == std::string::npos && after.find("+forward") != std::string::npos);
	CHECK(PanelState().toast_texts.empty());
	CHECK((RowKeyState(rig.model.Document(), 6).holds & (1u << (tasg::opHoldForward - 1))) != 0);
	// D is held from node 1 on: pressing it again on node 1 changes nothing, and says so.
	const unsigned revision = rig.model.DocumentRevision();
	std::vector<SEdit> same(1, MakeEdit(eEditSetHold, 1, tasg::opHoldMoveRight, 1));
	SFrameContext f = { &rig.c, &rig.model, &rig.view, &rig.nodes };
	CHECK(!ApplyPanelEdits(f, same));
	CHECK(rig.model.DocumentRevision() == revision);
	CHECK(PanelState().toast_texts.size() == 1 && !PanelState().toast_texts.empty() && PanelState().toast_texts[0].find("already held") != std::string::npos);
}

// A double click on a tile applies the element and leaves nothing armed; the new row is selected.
static void palette_double_click_leaves_nothing_armed()
{
	for (int armed_before = 0; armed_before < 2; ++armed_before)
	{
		SRig rig;
		rig.view.palette_tab = eTabTriggers;
		rig.Select(1);
		rig.Frame(MakeInput(5, 5, 0.5), false, true);
		const int t = TileIndex(eElTimerSteps);
		CHECK(t >= 0);
		if (t < 0) return;
		const SRect tile = PanelState().pal_tile_rects[t];
		if (armed_before) rig.view.armed_element = eElTimerSteps;
		const float x = (tile.x0 + tile.x1) * 0.5f, y = (tile.y0 + tile.y1) * 0.5f;
		const int before = NodeCount(rig.model.Document());
		for (int frame = 0; frame < 8; ++frame)
		{
			SInput in = MakeInput(x, y, 1 + frame * 0.05);
			if (frame == 1 || frame == 4) Press(in);
			if (frame == 4) in.double_click = true;
			if (frame == 2 || frame == 5) Hold(in);
			if (frame == 3 || frame == 6) Release(in);
			rig.Frame(in, false, true);
		}
		CHECK(NodeCount(rig.model.Document()) == before + 1);
		CHECK(rig.view.armed_element == -1);
		CHECK(rig.view.selected_nodes.size() == 1 && rig.view.selected_nodes[0] == 2);        // the new timer's row
		CHECK(WaitText(rig.model.Document(), 2) == "waitPH(10)");
	}
}

// The label goes to the document as UTF-8 and comes back as the same letters.
static void label_is_utf8_in_the_document()
{
	SRig rig;
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const STextRun* placeholder = FindText(log, "Label");
	CHECK(placeholder != 0);
	if (!placeholder) return;
	const SRect field = placeholder->ink;
	rig.Click(field);
	const float x = (field.x0 + field.x1) * 0.5f, y = (field.y0 + field.y1) * 0.5f;
	{ SInput in = MakeInput(x, y, 2); Type(in, "\xCF\xF0\xE8\xE2\xE5\xF2"); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 2.05); Key(in, eKeyEnter); rig.Frame(in); }
	rig.Frame(MakeInput(x, y, 2.1));
	std::vector<SNode> nodes; BuildNodes(rig.model.Document(), nodes);
	CHECK(nodes[1].label == "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82");
	CHECK(WriteScript(rig.model.Document()).find("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82") != std::string::npos);
	CHECK(FindText(log, "\xCF\xF0\xE8\xE2\xE5\xF2") != 0);                    // the field shows it again
}

static float c_close_inset() { return kChipCloseW * 0.5f; }   // the middle of a chip's close button, from its right end

static inline void DumpApplied(const CFakeModel& m) {   // for debugging a failing check
	 for (size_t i = 0; i < m.applied.size(); ++i) printf("  applied %d: kind %d a %d b %d c %d d %d\n", (int)i, (int)m.applied[i].kind, m.applied[i].a, m.applied[i].b, m.applied[i].c, m.applied[i].d); }

static void ClickAt(SRig& rig, float x, float y, double t0, bool palette = false)
{
	SRect r = { x - 1, y - 1, x + 1, y + 1 };
	rig.Click(r, true, palette, false, t0);
}

// The element applied to the selected node as the palette's double click does it.
static int ApplyElementOnNodeForTest(SRig& rig, int element_id)
{
	BuildNodeViews(rig.model, rig.nodes);
	rig.c.BeginFrame(MakeInput(5, 5, 0.9), &g_atlas);
	SFrameContext f = { &rig.c, &rig.model, &rig.view, &rig.nodes };
	const int row = ApplyElementOnNode(f, element_id, rig.view.selected_nodes.empty() ? 0 : rig.view.selected_nodes[0]);
	rig.c.EndFrame();
	return row;
}

// Every edit a panel sends carries the model's ambient strafebot state in d.
static void keypad_edit_carries_ambient()
{
	SRig rig;
	rig.model.SetAmbientStrafebot(3);
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	rig.model.applied.clear();
	rig.Click(PanelState().ins_keys[0]);
	CHECK(rig.model.applied.size() == 1 && rig.model.applied[0].kind == eEditSetHold && rig.model.applied[0].d == 3);
}

// The dial held still sends nothing: the model's revision does not move.
static void dial_held_still_sends_nothing()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect dial = PanelState().ins_dial;
	CHECK(Width(dial) > 0);
	const float x = dial.x1 - Width(dial) * 0.2f, y = dial.y0 + Height(dial) * 0.2f;    // up and right: about 45 degrees
	{ SInput in = MakeInput(x, y, 1); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.05); Press(in); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.1); Hold(in); rig.Frame(in); }
	const unsigned revision = rig.model.DocumentRevision();
	float v = 0;
	CHECK(YawItemOf(rig.model.Document(), 1, &v) >= 0 && v > 10.f && v < 80.f);
	for (int frame = 0; frame < 5; ++frame) { SInput in = MakeInput(x, y, 1.15 + frame * 0.05); Hold(in); rig.Frame(in); }
	CHECK(rig.model.DocumentRevision() == revision);
	{ SInput in = MakeInput(x, y, 2); Release(in); rig.Frame(in); }
	CHECK(rig.model.Undo() && YawItemOf(rig.model.Document(), 1, 0) == -1);               // one undo step
}

// A refused edit: a toast with the document's text, the document unchanged.
static void refused_edit_shows_the_documents_text()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const std::string before = WriteScript(rig.model.Document());
	// Drop Jump hold on the jump row's inspector: the take-off node refuses a jump hold.
	rig.Select(3);
	rig.Frame(MakeInput(5, 5, 0.6));
	PanelState().toast_texts.clear();
	rig.drag.active = true; rig.drag.element_id = eElJumpHold;
	SInput in = MakeInput(SRig::Inspector().x0 + 100, SRig::Inspector().y1 - 20, 1); Release(in);
	rig.Frame(in);
	rig.drag.active = false;
	CHECK(WriteScript(rig.model.Document()) == before);
	CHECK(PanelState().toast_texts.size() == 1);
	std::string error;
	{
		SDocument copy = rig.model.Document();
		std::vector<SEdit> edits; ElementEditsOnNode(eElJumpHold, copy, 3, rig.view, 1, edits);
		CHECK(!edits.empty() && !ApplyEdit(copy, edits[0], &error));
	}
	std::string shown; Utf8ToCp1251(error, shown);
	CHECK(!PanelState().toast_texts.empty() && PanelState().toast_texts[0] == shown);
}

// A read-only document: no control sends an edit, the reason is shown and is the controls' tooltip.
static void read_only_sends_nothing()
{
	SRig rig;
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	rig.model.SetReadOnly("open in another editor");
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const std::string before = WriteScript(rig.model.Document());
	rig.model.applied.clear();
	const SPanelState s = PanelState();
	rig.Click(s.ins_keys[0], true, false, false, 1);
	rig.Click(s.ins_yaw_step[2], true, false, false, 2);
	rig.Click(s.ins_count_plus, true, false, false, 3);
	rig.Click(s.ins_label, true, false, false, 4);
	{ SInput in = MakeInput((s.ins_label.x0 + s.ins_label.x1) * 0.5f, (s.ins_label.y0 + s.ins_label.y1) * 0.5f, 5); Type(in, "x"); rig.Frame(in); }
	CHECK(!rig.c.KeysTaken());                                                  // the label took no focus
	CHECK(rig.model.applied.empty() && WriteScript(rig.model.Document()) == before);
	CHECK(FindTextContaining(log, "open in another editor") != 0);
	rig.Frame(MakeInput((s.ins_keys[0].x0 + s.ins_keys[0].x1) * 0.5f, (s.ins_keys[0].y0 + s.ins_keys[0].y1) * 0.5f, 6));
	CHECK(rig.c.TooltipText() == "Read-only: open in another editor");
	// The palette arms nothing.
	rig.view.palette_tab = eTabKeys;
	rig.Frame(MakeInput(5, 5, 7), false, true);
	const int w = TileIndex(eElForward);
	if (w >= 0) rig.Click(PanelState().pal_tile_rects[w], false, true, false, 8);
	CHECK(rig.view.armed_element == -1);
}

// The strafebot control: on a plain row from that node on, on a jump row that jump only; both with d.
static void strafebot_control_edits()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	SRect seg = PanelState().ins_strafebot;
	CHECK(Width(seg) > 0);
	rig.model.applied.clear();
	ClickAt(rig, seg.x1 - Width(seg) / 8.f, (seg.y0 + seg.y1) * 0.5f, 1);         // Right
	CHECK(rig.model.applied.size() == 1 && rig.model.applied[0].kind == eEditSetStrafebot && rig.model.applied[0].a == 1
	      && rig.model.applied[0].b == 1 && rig.model.applied[0].c == 2 && rig.model.applied[0].d == 1);
	rig.Select(3);
	rig.Frame(MakeInput(5, 5, 2));
	seg = PanelState().ins_strafebot;
	rig.model.applied.clear();
	ClickAt(rig, seg.x0 + Width(seg) * 5.f / 8.f, (seg.y0 + seg.y1) * 0.5f, 3);    // Left
	CHECK(rig.model.applied.size() == 1 && rig.model.applied[0].kind == eEditSetJumpStrafed && rig.model.applied[0].a == 2
	      && rig.model.applied[0].b == 1 && rig.model.applied[0].c == 1 && rig.model.applied[0].d == 1);
}

// Q2 of play test 2: with the ambient state on and no token, the shown state is Auto; a click on it is
// no edit, a click on Off is one edit (with the ambient state) and the document writes it at the node.
static void strafebot_click_on_the_shown_state_is_no_edit()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect seg = PanelState().ins_strafebot;
	CHECK(Width(seg) > 0);
	rig.model.applied.clear();
	ClickAt(rig, seg.x0 + Width(seg) * 3.f / 8.f, (seg.y0 + seg.y1) * 0.5f, 1);   // Auto, the shown state
	CHECK(rig.model.applied.empty());
	ClickAt(rig, seg.x0 + Width(seg) * 1.f / 8.f, (seg.y0 + seg.y1) * 0.5f, 2);   // Off
	CHECK(rig.model.applied.size() == 1 && rig.model.applied[0].kind == eEditSetStrafebot && rig.model.applied[0].a == 1
	      && rig.model.applied[0].b == 0 && rig.model.applied[0].d == 1);
	// the document keeps the head of the script as it is
	SDocument doc = Doc();
	const std::string before = WriteScript(doc);
	std::string error;
	CHECK(ApplyEdit(doc, rig.model.applied[0], &error));
	CHECK(WriteScript(doc).find("[script_event]\r\ntas_strafebot") == std::string::npos);
}

/// Ruling 1 of fix round 1 of Task 27: a click on the switch of a plain row says how many later jumps it
// changed; no toast when none changes. The script has one jump (node 3, taken off in node 2).
static void strafebot_click_says_what_it_did()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	SRect seg = PanelState().ins_strafebot;
	PanelState().toast_texts.clear();
	ClickAt(rig, seg.x0 + Width(seg) * 1.f / 8.f, (seg.y0 + seg.y1) * 0.5f, 1);   // Off, the ambient state is on
	CHECK(PanelState().toast_texts.size() == 1 && !PanelState().toast_texts.empty()
	      && PanelState().toast_texts[0] == "Strafebot off from here: 1 later jumps run without it");
	seg = PanelState().ins_strafebot;
	PanelState().toast_texts.clear();
	ClickAt(rig, seg.x0 + Width(seg) * 3.f / 8.f, (seg.y0 + seg.y1) * 0.5f, 2);   // Auto
	CHECK(PanelState().toast_texts.size() == 1 && !PanelState().toast_texts.empty()
	      && PanelState().toast_texts[0] == "Strafebot on from here: 1 later jumps run with it");
	// The last node has no jump after it: the click is an edit and says nothing.
	rig.Select(NodeCount(rig.model.Document()) - 1);
	rig.Frame(MakeInput(5, 5, 3));
	seg = PanelState().ins_strafebot;
	CHECK(Width(seg) > 0);
	const std::string before = WriteScript(rig.model.Document());
	PanelState().toast_texts.clear();
	ClickAt(rig, seg.x0 + Width(seg) * 1.f / 8.f, (seg.y0 + seg.y1) * 0.5f, 4);   // Off
	CHECK(WriteScript(rig.model.Document()) != before);
	CHECK(PanelState().toast_texts.empty());
}

// Fix round 2 of Task 27, ruling 1: a jump with a timer in its air (the editor makes it when it puts an
// element there) has no jump row, and the toast still counts it: the count is of the document's +jump
// items from the node on. The script has two jumps after node 1, the first one split.
static void strafebot_click_counts_split_jumps()
{
	static const char* const kSplit =
		"[script_stats]\r\n"
		"script_type = level\r\n"
		"level_name = l05_bar\r\n"
		"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\n"
		"save_name = tas_test\r\n"
		"\r\n"
		"[script_event]\r\n"
		"yaw(0); +autosprint\r\n"
		"waitPH(50); +moveright\r\n"
		"waitPH(20); +jump; airborne(); -jump; waitPH(35); ground()\r\n"
		"waitPH(10); +jump; airborne(); -jump; ground(); waitPH(4)\r\n";
	SRig rig(kSplit);
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	SRect seg = PanelState().ins_strafebot;
	CHECK(Width(seg) > 0);
	PanelState().toast_texts.clear();
	ClickAt(rig, seg.x0 + Width(seg) * 1.f / 8.f, (seg.y0 + seg.y1) * 0.5f, 1);   // Off, the ambient state is on
	CHECK(PanelState().toast_texts.size() == 1 && !PanelState().toast_texts.empty()
	      && PanelState().toast_texts[0] == "Strafebot off from here: 2 later jumps run without it");
}

// R1 of play test 3: after a click on Off at a node that is not a jump, the switch shows the state the node
// runs with (Off) and its caption no longer says "ambient"; a second click on the shown segment is silent,
// as the click on the shown Auto was before the edit. Undo shows Auto and "ambient: on" again. The gate
// of the first script takes a jump off in its own node (the Bar's gates do), the second has none.
static const char* const kGateJumpScript =
	"[script_stats]\r\n"
	"script_type = level\r\n"
	"level_name = l05_bar\r\n"
	"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\n"
	"save_name = tas_test\r\n"
	"\r\n"
	"[script_event]\r\n"
	"yaw(0); +autosprint\r\n"
	"waitPH(50); +moveright\r\n"
	"zone(0, 1, 5 | 2, 3, 0.2, 0, 0); +jump; airborne(); -jump; ground(); waitPH(4)\r\n"
	"waitPH(20); +jump; airborne(); -jump; ground(); waitPH(4)\r\n";

static int ShownAfterFrame(SRig& rig, double t, bool* out_caption_ambient)
{
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	rig.Frame(MakeInput(5, 5, t));
	rig.c.Draw().SetLog(0);
	if (out_caption_ambient) *out_caption_ambient = FindTextContaining(log, "ambient") != 0;
	return PanelState().ins_strafebot_shown;
}

static void strafebot_switch_shows_the_state_the_node_runs_with_case(const char* script, int gate, int ambient, int click, int clicked_state)
{
	SRig rig(script);
	rig.model.SetAmbientStrafebot(ambient);
	rig.Select(gate);
	bool amb = false;
	const int start = ambient == 0 ? 0 : 1;
	CHECK(ShownAfterFrame(rig, 0.5, &amb) == start && amb);
	const SRect seg = PanelState().ins_strafebot;
	CHECK(Width(seg) > 0);
	rig.model.applied.clear();
	PanelState().toast_texts.clear();
	ClickAt(rig, seg.x0 + Width(seg) * (click * 2 + 1) / 8.f, (seg.y0 + seg.y1) * 0.5f, 1);
	CHECK(rig.model.applied.size() == 1 && rig.model.applied[0].kind == eEditSetStrafebot);
	CHECK(ShownAfterFrame(rig, 3, &amb) == clicked_state);
	CHECK(!amb);
	// the second click on the shown segment: no edit, no toast
	const SRect seg2 = PanelState().ins_strafebot;
	rig.model.applied.clear();
	PanelState().toast_texts.clear();
	ClickAt(rig, seg2.x0 + Width(seg2) * (click * 2 + 1) / 8.f, (seg2.y0 + seg2.y1) * 0.5f, 4);
	CHECK(rig.model.applied.empty());
	CHECK(PanelState().toast_texts.empty());
	CHECK(ShownAfterFrame(rig, 7, &amb) == clicked_state && !amb);
	// undo: the shown state of the start and the ambient caption again
	CHECK(rig.model.Undo());
	CHECK(ShownAfterFrame(rig, 8, &amb) == start && amb);
}

static void strafebot_switch_shows_the_state_the_node_runs_with()
{
	strafebot_switch_shows_the_state_the_node_runs_with_case(kGateJumpScript, 2, 1, 0, 0);     // a gate with a take-off: ambient on, Off
	strafebot_switch_shows_the_state_the_node_runs_with_case(kGateJumpScript, 2, 0, 1, 1);     // ambient off, Auto
	strafebot_switch_shows_the_state_the_node_runs_with_case(kScript, 6, 1, 0, 0);             // a gate without a jump
	strafebot_switch_shows_the_state_the_node_runs_with_case(kScript, 6, 0, 1, 1);
	strafebot_switch_shows_the_state_the_node_runs_with_case(kScript, 1, 1, 0, 0);             // a timer
}

// Minor 19: the caption of the switch is converted the way the outline's titles are: the dot is the
// one byte 0xB7 of Windows-1251, not the two bytes of UTF-8 (the game showed a stray letter).
static void strafebot_caption_is_converted()
{
	SRig rig;
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	CHECK(FindText(log, "Strafebot \xB7 ambient: on") != 0);
	CHECK(FindTextContaining(log, "\xC2") == 0);
}

// Chips: the start row lists its two items; the close button removes one.
static void chips_are_listed_and_removed()
{
	SRig rig;
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	rig.Select(0);
	rig.Frame(MakeInput(5, 5, 0.5));
	CHECK(PanelState().ins_chip_rects.size() == 2);
	CHECK(FindText(log, ItemChipText(rig.model.Document().items[PanelState().ins_chip_items[1]]).c_str()) != 0);
	if (PanelState().ins_chip_rects.size() != 2) return;
	const SRect chip = PanelState().ins_chip_rects[1];
	ClickAt(rig, chip.x1 - c_close_inset(), (chip.y0 + chip.y1) * 0.5f, 1);
	CHECK(WriteScript(rig.model.Document()).find("+autosprint") == std::string::npos);
	CHECK(WriteScript(rig.model.Document()).find("yaw(0)") != std::string::npos);
}

// The timer's count: plus and minus by one; the heading has the row's number first.
static void timer_count_buttons()
{
	SRig rig;
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	CHECK(FindText(log, "2  ") != 0);
	rig.Click(PanelState().ins_count_plus, true, false, false, 1);
	CHECK(WaitText(rig.model.Document(), 1) == "waitPH(51)");
	rig.Click(PanelState().ins_count_minus, true, false, false, 2);
	rig.Click(PanelState().ins_count_minus, true, false, false, 3);
	CHECK(WaitText(rig.model.Document(), 1) == "waitPH(49)");
}

// Free text: a Console element is placed with its placeholder and the chip open as a focused field;
// Enter writes the typed command.
static void console_element_opens_its_text()
{
	SRig rig;
	rig.view.palette_tab = eTabConsole;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5), true, true);
	const int t = TileIndex(eElConsole);
	CHECK(t >= 0);
	if (t < 0) return;
	const SRect tile = PanelState().pal_tile_rects[t];
	const float x = (tile.x0 + tile.x1) * 0.5f, y = (tile.y0 + tile.y1) * 0.5f;
	for (int frame = 0; frame < 8; ++frame)
	{
		SInput in = MakeInput(x, y, 1 + frame * 0.05);
		if (frame == 1 || frame == 4) Press(in);
		if (frame == 4) in.double_click = true;
		if (frame == 2 || frame == 5) Hold(in);
		if (frame == 3 || frame == 6) Release(in);
		rig.Frame(in, true, true);
	}
	CHECK(PanelState().ins_edit_item >= 0 && rig.c.KeysTaken());
	{ SInput in = MakeInput(5, 5, 2); Type(in, "echo hi"); rig.Frame(in, true, true); }
	{ SInput in = MakeInput(5, 5, 2.05); Key(in, eKeyEnter); rig.Frame(in, true, true); }
	rig.Frame(MakeInput(5, 5, 2.1), true, true);
	CHECK(WriteScript(rig.model.Document()).find("echo hi") != std::string::npos);
	CHECK(PanelState().ins_edit_item == -1);
	// A click on the chip opens it again.
	int k = -1;
	for (size_t i = 0; i < PanelState().ins_chip_items.size(); ++i)
		if (rig.model.Document().items[PanelState().ins_chip_items[i]].kind == eItemConsole) k = (int)i;
	CHECK(k >= 0);
	if (k < 0) return;
	const SRect chip = PanelState().ins_chip_rects[k];
	ClickAt(rig, chip.x0 + 8, (chip.y0 + chip.y1) * 0.5f, 3);
	rig.Frame(MakeInput(5, 5, 3.5));
	CHECK(PanelState().ins_edit_item >= 0);
	{ SInput in = MakeInput(5, 5, 4); Key(in, eKeyEscape); rig.Frame(in); }
	rig.Frame(MakeInput(5, 5, 4.1));
	CHECK(PanelState().ins_edit_item == -1);
}

// The text of node k's line in the event section (the whole line, without its line end).
static std::string EventLine(const SDocument& doc, int line)
{
	const std::string text = EventText(doc);
	size_t at = 0;
	for (int i = 0; i < line && at != std::string::npos; ++i) { at = text.find("\r\n", at); if (at != std::string::npos) at += 2; }
	if (at == std::string::npos) return "";
	const size_t end = text.find("\r\n", at);
	return text.substr(at, end == std::string::npos ? std::string::npos : end - at);
}

// A chip dragged behind the next one moves there: eEditMoveItem in the row's node, at the position
// counted after the item is taken out.
static void chip_reorder_by_drag()
{
	SRig rig;
	rig.Select(0);
	rig.Frame(MakeInput(5, 5, 0.5));
	CHECK(PanelState().ins_chip_rects.size() == 2);
	if (PanelState().ins_chip_rects.size() != 2) return;
	const SRect a = PanelState().ins_chip_rects[0], b = PanelState().ins_chip_rects[1];
	const float ax = a.x0 + 8, ay = (a.y0 + a.y1) * 0.5f, bx = b.x1 - c_close_inset() - 12, by = (b.y0 + b.y1) * 0.5f;   // the right half of b, left of its close button
	rig.model.applied.clear();
	for (int frame = 0; frame < 7; ++frame)
	{
		const float t = frame < 2 ? 0.f : (frame - 1) / 4.f > 1 ? 1.f : (frame - 1) / 4.f;
		SInput in = MakeInput(ax + (bx - ax) * t, ay + (by - ay) * t, 1 + frame * 0.05);
		if (frame == 1) Press(in); else if (frame < 6) Hold(in); else Release(in);
		rig.Frame(in);
	}
	CHECK(rig.model.applied.size() == 1 && rig.model.applied[0].kind == eEditMoveItem && rig.model.applied[0].a == 0 && rig.model.applied[0].b == 0 && rig.model.applied[0].c == 1);
	CHECK(EventLine(rig.model.Document(), 0) == "+autosprint; yaw(0)");
}

// A jump row lists its take-off keys and its landing keys in two lists, take-off first.
static void jump_row_lists_take_off_and_landing()
{
	SRig rig;
	{
		SDocument doc = rig.model.Document();
		SViewState view; DefaultViewState(view);
		view.jump_keys = 1; view.jump_keys_this_jump_only = true;
		std::vector<SEdit> edits; ElementEditsOnNode(eElJump, doc, 6, view, 0, edits);
		for (size_t i = 0; i < edits.size(); ++i) CHECK(rig.model.Apply(edits[i]));
	}
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	rig.Select(7);                                                            // the new jump's row (its airborne node)
	rig.Frame(MakeInput(5, 5, 0.5));
	const SPanelState& s = PanelState();
	const SDocument& doc = rig.model.Document();
	CHECK(s.ins_chip_items.size() == 2);
	if (s.ins_chip_items.size() != 2) return;
	const SItem& press = doc.items[s.ins_chip_items[0]];
	const SItem& release = doc.items[s.ins_chip_items[1]];
	CHECK(press.kind == eItemHold && press.info.hold_on && press.info.opcode == tasg::opHoldForward);
	CHECK(release.kind == eItemHold && !release.info.hold_on && release.info.opcode == tasg::opHoldForward);
	CHECK(s.ins_chip_rects[0].y1 <= s.ins_chip_rects[1].y0);                  // the landing list below the take-off list
	const STextRun* hold = FindText(log, "hold W");
	const STextRun* rel = FindText(log, "release W");
	CHECK(hold && rel && TextInside(*hold, s.ins_chip_rects[0]) && TextInside(*rel, s.ins_chip_rects[1]));
}

// Ticks after landing: minus and plus change the jump's wait; a jump without one gets it with "add wait"
// (the document writes it as a line of its own; it is the jump's wait after landing).
static void ticks_after_landing()
{
	SRig rig;
	rig.Select(3);                                                            // the jump of node 2
	rig.Frame(MakeInput(5, 5, 0.5));
	CHECK(Width(PanelState().ins_count_minus) > 0 && Width(PanelState().ins_add_wait) == 0);
	rig.Click(PanelState().ins_count_minus, true, false, false, 1);
	CHECK(WaitText(rig.model.Document(), 5) == "waitPH(3)");
	rig.Click(PanelState().ins_count_plus, true, false, false, 2);
	rig.Click(PanelState().ins_count_plus, true, false, false, 3);
	CHECK(WaitText(rig.model.Document(), 5) == "waitPH(5)");
	// Without a wait after landing: "add wait" writes waitPH(4) after the landing.
	CHECK(rig.model.Apply(MakeEdit(eEditDeleteNode, 5)));
	CHECK(EventLine(rig.model.Document(), 2) == "waitPH(20); +jump; airborne(); -jump; ground()");
	rig.Frame(MakeInput(5, 5, 4));
	CHECK(Width(PanelState().ins_add_wait) > 0 && Width(PanelState().ins_count_minus) == 0);
	rig.Click(PanelState().ins_add_wait, true, false, false, 5);
	CHECK(EventLine(rig.model.Document(), 3) == "waitPH(4)");
	std::vector<SNode> nodes; std::vector<SJump> jumps; BuildNodes(rig.model.Document(), nodes); FindJumps(rig.model.Document(), nodes, jumps);
	CHECK(jumps.size() == 1 && jumps[0].item_wait_after >= 0 && rig.model.Document().items[jumps[0].item_wait_after].info.text == "waitPH(4)");   // the jump's own wait after landing
	rig.Frame(MakeInput(5, 5, 6));
	CHECK(Width(PanelState().ins_count_minus) > 0);
}

// The four yaw steps: -1, -0.1, +0.1, +1 on the yaw in force.
static void yaw_step_buttons()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const float steps[4] = { 1.f, 0.1f, -0.1f, -1.f };
	const int buttons[4] = { 3, 2, 1, 0 };
	const float want[4] = { 1.f, 1.1f, 1.f, 0.f };
	for (int k = 0; k < 4; ++k)
	{
		rig.Click(PanelState().ins_yaw_step[buttons[k]], true, false, false, 1 + k);
		float v = 99.f;
		CHECK(YawItemOf(rig.model.Document(), 1, &v) >= 0 && close_to(v, want[k]));
		if (!close_to(v, want[k])) printf("  step %g: yaw %g, want %g\n", steps[k], v, want[k]);
	}
}

// Windows-1251 in full at the boundary: No, the typographic quotes and the trade mark sign come back.
static void cp1251_round_trip()
{
	const std::string utf8 = "\xE2\x84\x96 \xE2\x80\x9C" "a" "\xE2\x80\x9D \xE2\x80\x98" "b" "\xE2\x80\x99 \xE2\x84\xA2 \xE2\x82\xAC";
	std::string cp, back;
	Utf8ToCp1251(utf8, cp);
	CHECK(cp == "\xB9 \x93" "a" "\x94 \x91" "b" "\x92 \x99 \x88");
	Cp1251ToUtf8(cp, back);
	CHECK(back == utf8);
	for (int ch = 0x80; ch < 0x100; ++ch)                                      // every code but the unused 0x98 goes there and back
	{
		if (ch == 0x98) continue;
		std::string one(1, (char)ch), u, again;
		Cp1251ToUtf8(one, u); Utf8ToCp1251(u, again);
		CHECK(again == one);
		if (again != one) printf("  0x%02X\n", ch);
	}
}

// An element dropped on the inspector (not on the trigger's row) selects the row it adds.
static void inspector_drop_selects_the_new_row()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	rig.drag.active = true; rig.drag.element_id = eElTimerSteps; rig.drag.start_x = 100; rig.drag.start_y = 900;
	SInput in = MakeInput(SRig::Inspector().x0 + 100, SRig::Inspector().y1 - 20, 1); Release(in);
	rig.Frame(in);
	rig.drag.active = false;
	CHECK(WaitText(rig.model.Document(), 2) == "waitPH(10)");
	CHECK(rig.view.selected_nodes.size() == 1 && rig.view.selected_nodes[0] == 2);
}

// A list refused in its middle (a jump chain with a refused edit after its first jump): nothing is
// applied, one toast says why.
static void refusal_in_the_middle_of_a_chain()
{
	SRig rig;
	SViewState view; DefaultViewState(view);
	std::vector<SEdit> edits;
	ElementEditsOnNode(eElJumpChain, rig.model.Document(), 1, view, 0, edits);
	CHECK(edits.size() >= 3);
	edits.insert(edits.begin() + 1, MakeEdit(eEditSetHold, 2, tasg::opHoldJump, 1));    // the jump hold of a take-off node: refused
	const std::string before = WriteScript(rig.model.Document());
	PanelState().toast_texts.clear();
	rig.model.applied.clear();
	SFrameContext f = { &rig.c, &rig.model, &rig.view, &rig.nodes };
	CHECK(!ApplyPanelEdits(f, edits));
	CHECK(WriteScript(rig.model.Document()) == before && rig.model.applied.empty() && !rig.model.CanUndo());
	CHECK(PanelState().toast_texts.size() == 1);
}

// A number field committed with its value unchanged sends nothing and shows no toast.
static void unchanged_number_sends_nothing()
{
	SRig rig;
	rig.Select(6);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect x_field = PanelState().ins_fields[0];
	const float x = (x_field.x0 + x_field.x1) * 0.5f, y = (x_field.y0 + x_field.y1) * 0.5f;
	PanelState().toast_texts.clear();
	rig.model.applied.clear();
	{ SInput in = MakeInput(x, y, 1); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.03); Press(in); rig.Frame(in); }                     // a click on the field: typing
	{ SInput in = MakeInput(x, y, 1.05); Release(in); rig.Frame(in); }
	rig.Frame(MakeInput(x, y, 1.1));
	{ SInput in = MakeInput(x, y, 1.15); Key(in, eKeyEnter); rig.Frame(in); }            // committed as it is
	rig.Frame(MakeInput(x, y, 1.2));
	CHECK(!rig.c.KeysTaken());
	CHECK(rig.model.applied.empty() && PanelState().toast_texts.empty());
}

// An open free-text chip commits what was typed when the user clicks elsewhere.
static void free_text_commits_on_a_click_elsewhere()
{
	SRig rig;
	rig.view.palette_tab = eTabConsole;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5), true, true);
	CHECK(ApplyElementOnNodeForTest(rig, eElConsole) >= -1);
	rig.Frame(MakeInput(5, 5, 1), true, true);
	CHECK(PanelState().ins_edit_item >= 0);
	{ SInput in = MakeInput(5, 5, 2); Type(in, "echo far"); rig.Frame(in, true, true); }
	const SRect panel = SRig::Inspector();
	ClickAt(rig, panel.x0 + 40, panel.y1 - 12, 3);                           // a press on the panel, away from the field
	rig.Frame(MakeInput(5, 5, 4));
	CHECK(WriteScript(rig.model.Document()).find("echo far") != std::string::npos);
	CHECK(PanelState().ins_edit_item == -1);
}

// The gate's length, height and width fields show and take full sizes in metres; the zone stores
// half extents. A gate of 2 by 3 by 0.2 m (pitched; since Task 22 every gate has the width row) shows 2.000,
// 3.000 and 0.200, and 4 typed into length writes 2 into the zone.
static void gate_fields_are_full_sizes()
{
	SRig rig;
	rig.model.Load(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\nyaw(0); +autosprint\r\nzone(0, 1, 5 | 1, 1.5, 0.1, 0, 10)\r\n");
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SPanelState& s = PanelState();
	CHECK(FindTextIn(log, "2.000", s.ins_fields[3]) != 0);                       // length
	CHECK(FindTextIn(log, "3.000", s.ins_fields[4]) != 0);                       // height
	CHECK(FindTextIn(log, "0.200", s.ins_fields[6]) != 0);                       // width
	rig.c.Draw().SetLog(0);
	const SRect length = s.ins_fields[3];
	const float x = (length.x0 + length.x1) * 0.5f, y = (length.y0 + length.y1) * 0.5f;
	rig.Frame(MakeInput(x, y, 1));
	{ SInput in = MakeInput(x, y, 1.03); Press(in); rig.Frame(in); }                     // a click on the field: typing
	{ SInput in = MakeInput(x, y, 1.05); Release(in); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.1); Type(in, "4"); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.15); Key(in, eKeyEnter); rig.Frame(in); }
	rig.Frame(MakeInput(x, y, 1.2));
	std::vector<SNode> nodes; BuildNodes(rig.model.Document(), nodes);
	const SItem& wait = rig.model.Document().items[nodes[1].wait_item];
	CHECK(close_to(wait.info.zone.extents.x, 2.f) && close_to(wait.info.zone.extents.y, 1.5f) && close_to(wait.info.zone.extents.z, 0.1f));
}

// A text that does not survive the way through Windows-1251 is shown in a disabled field with the
// reason as its tooltip and never written back: focus and Enter leave the document's bytes as they
// are. A free-text chip of such a token does not open, and says why.
static void text_outside_the_code_page_is_left_alone()
{
	SRig rig;
	rig.model.Load(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\nyaw(0); +autosprint\r\n;@ label=\"caf\xC3\xA9 \xE2\x82\xAC\"\r\nwaitPH(50); echo na\xC3\xAFve\r\n");
	const std::string before = WriteScript(rig.model.Document());
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect label = PanelState().ins_label;
	CHECK(Width(label) > 0);
	const float x = (label.x0 + label.x1) * 0.5f, y = (label.y0 + label.y1) * 0.5f;
	rig.Click(label, true, false, false, 1);
	{ SInput in = MakeInput(x, y, 2); Type(in, "x"); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 2.05); Key(in, eKeyEnter); rig.Frame(in); }
	rig.Frame(MakeInput(x, y, 2.1));
	CHECK(!rig.c.KeysTaken());                                                  // the field took no focus
	for (int frame = 0; frame < 12; ++frame) rig.Frame(MakeInput(x, y, 3 + frame * 0.1));
	CHECK(rig.c.TooltipText().find("cannot show") != std::string::npos);
	// The chip of the token: a click opens no field.
	const SPanelState& s = PanelState();
	int chip = -1;
	for (size_t k = 0; k < s.ins_chip_items.size(); ++k)
		if (rig.model.Document().items[s.ins_chip_items[k]].info.text.find("na\xC3\xAFve") != std::string::npos) chip = (int)k;
	CHECK(chip >= 0);
	if (chip >= 0)
	{
		// The chip is drawn faded in its own category's colour (the theme's disabled fade).
		SDrawLog log;
		rig.c.Draw().SetLog(&log);
		rig.Frame(MakeInput(5, 5, 4.5));
		rig.c.Draw().SetLog(0);
		const SRect cr = PanelState().ins_chip_rects[chip];
		const STextRun* ink = 0;
		for (size_t i = 0; i < log.texts.size(); ++i)
			if (log.texts[i].x >= cr.x0 && log.texts[i].x < cr.x1 && log.texts[i].y >= cr.y0 - 2 && log.texts[i].y < cr.y1) ink = &log.texts[i];
		const Color normal = Mix(ItemColor(rig.model.Document().items[s.ins_chip_items[chip]]), kWhite, kChipInkMix);
		CHECK(ink != 0 && (ink->color & 0x00FFFFFFu) == (normal & 0x00FFFFFFu));      // the category's own hue
		CHECK(ink != 0 && (float)(normal >> 24) - (float)(ink->color >> 24) >= 255.f * (1.f - kDisabledFade) - 1.f);   // faded by at least the fade
		if (ink && g_test_fail) printf("  chip text \"%s\" in %08X\n", ink->text.c_str(), ink->color);
		const SRect r = s.ins_chip_rects[chip];
		const SRect body = { r.x0, r.y0, r.x0 + Width(r) * 0.5f, r.y1 };
		rig.Click(body, true, false, false, 5);
		CHECK(PanelState().ins_edit_item == -1);
		{ SInput in = MakeInput(5, 5, 6); Key(in, eKeyEnter); rig.Frame(in); }
	}
	CHECK(WriteScript(rig.model.Document()) == before);
	CHECK(rig.model.applied.empty());
}

// ---------------------------------------------------------------------------------------------
// Front-end polish 1
// ---------------------------------------------------------------------------------------------
// One frame of the inspector in rect r at a draw scale and atlas, the log of what it drew.
static void InspectorAt(SRig& rig, const SRect& r, float scale, const SAtlas* atlas, SDrawLog& log, double t)
{
	for (int k = 0; k < 2; ++k)                   // the second frame knows the content's height
	{
		log.texts.clear(); log.fills.clear();
		SInput in = MakeInput(5, 5, t + k * 0.05); in.scale = scale;
		BuildNodeViews(rig.model, rig.nodes);
		rig.c.Draw().SetLog(&log);
		rig.c.BeginFrame(in, atlas);
		SFrameContext f = { &rig.c, &rig.model, &rig.view, &rig.nodes };
		InspectorPanel(f, r, &rig.drag);
		rig.c.EndFrame();
		rig.c.Draw().SetLog(0);
	}
}

static const char* const kGateScript =
	"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
	"[script_event]\r\nyaw(0); +forward\r\nwaitPH(30)\r\nzone(0, 1, 2 | 2, 3, 0.2, 0, 0); yaw(15); +moveright\r\nwaitPH(20); +jump; airborne(); -jump; ground(); waitPH(4)\r\n";

// The gate's content keeps its width when the scroll bar shows: the strafebot control and the label
// end at the same x in a tall and in a short panel, and the bar stands right of them.
static void content_keeps_its_width_with_a_scroll_bar()
{
	SRig rig;
	rig.model.Load(kGateScript);
	rig.Select(2);
	SDrawLog log;
	const SRect tall = SRig::Inspector(), cut = MakeRect(tall.x0, tall.y0, Width(tall), 300);
	InspectorAt(rig, tall, 1, &g_atlas, log, 1);
	const SRect strafebot = PanelState().ins_strafebot, label = PanelState().ins_label;
	CHECK(CountFills(log, kScrollThumb, tall) == 0);
	CHECK(Width(strafebot) > 0 && Width(label) > 0);
	rig.Select(2);
	InspectorAt(rig, cut, 1, &g_atlas, log, 2);
	CHECK(CountFills(log, kScrollThumb, cut) == 1);
	CHECK(PanelState().ins_strafebot.x1 == strafebot.x1 && PanelState().ins_label.x1 == label.x1);
	for (size_t i = 0; i < log.fills.size(); ++i)
		if (log.fills[i].color == kScrollThumb) CHECK(log.fills[i].bounds.x0 >= label.x1 && log.fills[i].bounds.x1 <= cut.x1);
}

// The four numbers of a gate are drawn whole inside the panel at 1920 by 1080 and at 1280 by 720
// (in a band at the panel's bottom when the content scrolls); a timer at 1080 has them right under
// its label.
static bool NumberDrawn(const SDrawLog& log, const char* caption, const SRect& panel)
{
	const STextRun* cap = FindTextContaining(log, caption);
	if (!cap || !TextInside(*cap, panel)) { printf("  ... caption %s: %s\n", caption, cap ? "cut" : "missing"); return false; }
	for (size_t i = 0; i < log.texts.size(); ++i)
	{
		const STextRun& v = log.texts[i];
		if (v.font != eFontTitle || fabsf(v.x - cap->x) > 1 || v.y <= cap->y || v.y - cap->y > cap->h * 2.5f) continue;
		if (TextInside(v, panel)) return true;
		printf("  ... the value under %s is cut\n", caption);
		return false;
	}
	printf("  ... no value under %s\n", caption);
	return false;
}

static void numbers_are_always_in_view()
{
	const char* const captions[4] = { "Since node", "Speed at gate", "Next jump", "Peak speed" };
	for (int size = 0; size < 2; ++size)
	{
		SRig rig;
		rig.model.Load(kGateScript);
		rig.model.Seek(200);
		rig.Select(2);
		const float w = size ? 1280.f : 1920.f, h = size ? 720.f : 1080.f, scale = DrawScale(h, 1);
		SPanelRects rects;
		LayoutPanels(w, h, scale, rig.view, true, rects);
		const SAtlas* atlas = RealAtlas(scale);
		SDrawLog log;
		InspectorAt(rig, rects.inspector, scale, atlas ? atlas : &g_atlas, log, 1 + size);
		for (int k = 0; k < 4; ++k) CHECK(NumberDrawn(log, captions[k], rects.inspector));
		if (g_test_fail) printf("  ... at %g by %g\n", w, h);
	}
	// A timer at 1080: the numbers right under the label field.
	SRig rig;
	rig.model.Load(kGateScript);
	rig.Select(1);
	SDrawLog log;
	InspectorAt(rig, SRig::Inspector(), 1, &g_atlas, log, 3);
	const STextRun* cap = FindTextContaining(log, "Since ");
	CHECK(cap != 0 && Width(PanelState().ins_label) > 0);
	if (cap) CHECK(cap->y >= PanelState().ins_label.y1 && cap->y <= PanelState().ins_label.y1 + kInspectorGap * 2 + 2);
}

// "Ticks after landing" is drawn whole at 1280 by 720.
static void ticks_after_landing_label_fits_at_720()
{
	SRig rig;
	rig.Select(3);
	const float scale = DrawScale(720, 1);
	SPanelRects rects;
	LayoutPanels(1280, 720, scale, rig.view, true, rects);
	const SAtlas* atlas = RealAtlas(scale);
	SDrawLog log;
	InspectorAt(rig, rects.inspector, scale, atlas ? atlas : &g_atlas, log, 1);
	const STextRun* label = FindText(log, "Ticks after landing");
	CHECK(label != 0 && TextUnclipped(*label));
}

// The strafebot off: a grey pill (nothing lit); on to the right: the bot's violet.
static void strafebot_off_is_not_lit()
{
	SRig rig;
	rig.model.SetAmbientStrafebot(0);
	rig.Select(1);
	SDrawLog log;
	InspectorAt(rig, SRig::Inspector(), 1, &g_atlas, log, 0.5);
	const SRect seg = PanelState().ins_strafebot;
	CHECK(CountFills(log, kTextDim, seg) >= 1);
	CHECK(CountFillsMeeting(log, kCatMacro, seg) == 0 && CountFillsMeeting(log, kWorldBot, seg) == 0);
	ClickAt(rig, seg.x1 - Width(seg) / 8.f, (seg.y0 + seg.y1) * 0.5f, 1);         // Right
	for (int k = 0; k < 4; ++k) InspectorAt(rig, SRig::Inspector(), 1, &g_atlas, log, 2 + k * 0.5);     // the selection's fade settled
	CHECK(CountFills(log, kWorldBot, PanelState().ins_strafebot) >= 1);
	if (g_test_fail) for (size_t i = 0; i < log.fills.size(); ++i) if (BoxInside(log.fills[i].bounds, PanelState().ins_strafebot)) printf("  ... fill %08X\n", log.fills[i].color);
	if (g_test_fail) printf("  ... %d edits, %s\n", (int)rig.model.applied.size(), EventText(rig.model.Document()).c_str());
}

// Minus at 0 is disabled: its tooltip says why and a click sends nothing (a click leaves a trace).
static void minus_at_zero_is_disabled()
{
	SRig rig;
	rig.model.Load(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\nyaw(0)\r\nwaitPH(0)\r\nwaitPH(20); +jump; airborne(); -jump; ground(); waitPH(0)\r\n");
	const char* const which[2] = { "count", "wait after landing" };
	const int rows[2] = { 1, 3 };
	for (int k = 0; k < 2; ++k)
	{
		rig.Select(rows[k]);
		rig.Frame(MakeInput(5, 5, 1 + k));
		const SRect minus = PanelState().ins_count_minus;
		CHECK(Width(minus) > 0);
		rig.model.applied.clear();
		PanelState().toast_texts.clear();
		const float x = (minus.x0 + minus.x1) * 0.5f, y = (minus.y0 + minus.y1) * 0.5f;
		for (int frame = 0; frame < 12; ++frame) rig.Frame(MakeInput(x, y, 1.1 + k + frame * 0.05));
		CHECK(rig.c.TooltipText() == "Already 0");
		rig.Click(minus, true, false, false, 2.5 + k);
		CHECK(rig.model.applied.empty());
		if (g_test_fail) printf("  ... the %s\n", which[k]);
	}
}

// Task 16 (the play test's P26): a value is written as the decimal its field shows, never with
// float noise: the stored float is the nearest one of that decimal, and the script's number text is it.
static void written_values_are_the_shown_decimals()
{
	CHECK(tasg::FormatFloatShortest(SnapToStep(177.50002f, 1)) == "177.5");
	CHECK(tasg::FormatFloatShortest(SnapToStep(12.000001f, 1)) == "12");
	CHECK(tasg::FormatFloatShortest(SnapToStep(12.431001f, 3)) == "12.431");
	CHECK(tasg::FormatFloatShortest(SnapToStep(8.0060005f, 3)) == "8.006");
	CHECK(tasg::FormatFloatShortest(SnapToStep(-304.75702f, 3)) == "-304.757");
	CHECK(SnapToStep(-0.04f, 1) == 0.f && tasg::FormatFloatShortest(SnapToStep(-0.04f, 1)) == "0");
	CHECK(SnapToStep(318.0126f, 3) == 318.013f);
	// Every tenth of a degree and every millimetre over a range: the text has at most that many decimals.
	int noisy = 0;
	for (int i = -18000; i <= 18000; i += 7) {
		const float a = SnapToStep((float)i * 0.1f + 0.00002f, 1);
		const std::string t = tasg::FormatFloatShortest(a);
		const std::string::size_type dot = t.find('.');
		if (dot != std::string::npos && t.size() - dot - 1 > 1) ++noisy;
	}
	for (int i = -400000; i <= 400000; i += 37) {
		const float m = SnapToStep((float)i * 0.001f, 3);
		const std::string t = tasg::FormatFloatShortest(m);
		const std::string::size_type dot = t.find('.');
		if (dot != std::string::npos && t.size() - dot - 1 > 3) ++noisy;
	}
	CHECK(noisy == 0);
}

// Task 22 (G1b-I3): a Jump tile dropped on the inspector of the start node in the early start gets its
// lead, as every other way of placing it: a timer of one tick after the start, the jump after it, and
// the toast that says why.
static void jump_dropped_on_the_start_inspector_gets_its_lead()
{
	SRig rig;
	rig.model.Load("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nyaw(0); +forward\r\n");
	CHECK(rig.model.info_early_start);
	rig.Select(0);
	rig.Frame(MakeInput(5, 5, 0.5));
	PanelState().toast_texts.clear();
	rig.drag.active = true; rig.drag.element_id = eElJump; rig.drag.start_x = 100; rig.drag.start_y = 900;
	SInput in = MakeInput(SRig::Inspector().x0 + 100, SRig::Inspector().y1 - 20, 1); Release(in);
	rig.Frame(in);
	rig.drag.active = false;
	const std::string text = WriteScript(rig.model.Document());
	CHECK(text.find("+forward\r\nwaitPH(1)") != std::string::npos && text.find("+jump") > text.find("waitPH(1)"));
	bool told = false;
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) told = told || PanelState().toast_texts[i].find("start tick") != std::string::npos;
	CHECK(told);
	// The jump's row is the selection.
	BuildNodeViews(rig.model, rig.nodes);
	bool jump_selected = false;
	for (size_t i = 0; i < rig.nodes.size(); ++i) if (rig.nodes[i].is_jump && rig.view.selected_nodes.size() == 1 && rig.view.selected_nodes[0] == rig.nodes[i].node) jump_selected = true;
	CHECK(jump_selected);
	if (g_test_fail) printf("  %s\n", text.c_str());
}

// Task 22 (G1b-I6): every gate shows its width and pitch fields, a level gate 1 m wide or less too: the
// pitch typed as 90 is written, and a drag of the width through 1 m and back is one drag (the field
// stays under the pointer) and one undo step.
static void gate_width_and_pitch_are_always_there()
{
	SRig rig;
	rig.model.Load(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\nyaw(0); +autosprint\r\nzone(0, 1, 5 | 1, 1.5, 0.1, 0, 0)\r\n");
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SPanelState& s = PanelState();
	for (int k = 0; k < 8; ++k) CHECK(Width(s.ins_fields[k]) > 0);
	// The pitch typed.
	const SRect pitch = s.ins_fields[7];
	float x = (pitch.x0 + pitch.x1) * 0.5f, y = (pitch.y0 + pitch.y1) * 0.5f;
	rig.Frame(MakeInput(x, y, 1));
	{ SInput in = MakeInput(x, y, 1.03); Press(in); rig.Frame(in); }                     // a click on the field: typing
	{ SInput in = MakeInput(x, y, 1.05); Release(in); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.1); Type(in, "90"); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.15); Key(in, eKeyEnter); rig.Frame(in); }
	rig.Frame(MakeInput(5, 5, 1.2));
	std::vector<SNode> nodes; BuildNodes(rig.model.Document(), nodes);
	CHECK(close_to(rig.model.Document().items[nodes[1].wait_item].info.zone.pitch_deg, 90.f));
	// The width (2 m) dragged to 0.2 m and back to 1.4 m in one press.
	rig.model.Load(
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\nyaw(0); +autosprint\r\nzone(0, 1, 5 | 1, 1.5, 1, 0, 0)\r\n");
	rig.Frame(MakeInput(5, 5, 2));
	const SRect width = s.ins_fields[6];
	CHECK(Width(width) > 0);
	const std::string before = WriteScript(rig.model.Document());
	x = (width.x0 + width.x1) * 0.5f; y = (width.y0 + width.y1) * 0.5f;
	const float dx[12] = { 0, 0, -40, -80, -120, -160, -180, -140, -100, -80, -60, -60 };
	for (int frame = 0; frame < 12; ++frame)
	{
		SInput in = MakeInput(x + dx[frame], y, 3 + frame * 0.05);
		if (frame == 1) Press(in);
		else if (frame >= 2 && frame < 11) Hold(in);
		else if (frame == 11) Release(in);
		rig.Frame(in);
		CHECK(Width(s.ins_fields[6]) > 0);
	}
	rig.Frame(MakeInput(5, 5, 4));
	BuildNodes(rig.model.Document(), nodes);
	const float half = rig.model.Document().items[nodes[1].wait_item].info.zone.extents.z;
	CHECK(close_to(half, 0.7f));
	if (!close_to(half, 0.7f)) printf("  width %g m\n", half * 2);
	CHECK(rig.model.Undo() && WriteScript(rig.model.Document()) == before);
}

// Task 22, minor findings of the review: the count's minus and plus step a timer by a tick (G1b-M7:
// 10 ms on waitMS, the lockstep's steps on waitPH); the start's items stand under "At the start"
// (M10); a trigger dropped on the trigger that has that very token says "Nothing changed" (M12); the
// Ruler dropped on the inspector edits nothing and says why (M16); a timer's title rounds its count up
// as the replayer does (M22).
static void minor_findings_of_the_review()
{
	{
		SRig rig;
		rig.model.Load("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nyaw(0); +forward\r\nwaitMS(100)\r\nwaitPH(2.4)\r\nwaitPH(4)\r\n");
		rig.Select(1);
		rig.Frame(MakeInput(5, 5, 0.5));
		rig.Click(PanelState().ins_count_plus, true, false, false, 1);
		CHECK(WaitText(rig.model.Document(), 1) == "waitMS(110)");
		rig.Click(PanelState().ins_count_minus, true, false, false, 2);
		rig.Click(PanelState().ins_count_minus, true, false, false, 3);
		CHECK(WaitText(rig.model.Document(), 1) == "waitMS(90)");
		rig.model.info_lockstep = 2;
		rig.Select(2);
		rig.Frame(MakeInput(5, 5, 4));
		BuildNodeViews(rig.model, rig.nodes);
		CHECK(rig.nodes.size() == 4 && rig.nodes[2].title == "Timer 3 steps");
		rig.Select(3);
		rig.Frame(MakeInput(5, 5, 4.5));
		rig.Click(PanelState().ins_count_plus, true, false, false, 5);
		CHECK(WaitText(rig.model.Document(), 3) == "waitPH(6)");
		if (g_test_fail) { printf("  %s, plus %g %g\n", WaitText(rig.model.Document(), 3).c_str(), PanelState().ins_count_plus.x0, PanelState().ins_count_plus.y0); for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) printf("  toast %s\n", PanelState().toast_texts[i].c_str()); }
	}
	{
		// Caption draws its letters one by one: the captions are read back as the rows of capitals.
		SRig rig;
		SDrawLog log;
		rig.c.Draw().SetLog(&log);
		rig.Select(0);
		rig.Frame(MakeInput(5, 5, 0.5));
		std::map<int, std::string> lines;
		for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text.size() == 1) lines[(int)log.texts[i].y] += log.texts[i].text;
		bool start = false, triggers = false;
		for (std::map<int, std::string>::const_iterator l = lines.begin(); l != lines.end(); ++l)
		{
			if (l->second.find("AT THE START") != std::string::npos) start = true;
			if (l->second.find("WHEN IT TRIGGERS") != std::string::npos) triggers = true;
		}
		CHECK(start && !triggers);
		if (!start || triggers) for (std::map<int, std::string>::const_iterator l = lines.begin(); l != lines.end(); ++l) printf("  %d: %s\n", l->first, l->second.c_str());
		rig.c.Draw().SetLog(0);
	}
	{
		SRig rig;
		rig.model.Load("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nyaw(0); +forward\r\nwaitPH(10)\r\n");
		rig.Select(1);                                                       // waitPH(10): what the Timer steps tile writes
		rig.Frame(MakeInput(5, 5, 0.5));
		const SRect trigger = PanelState().ins_trigger;
		CHECK(Width(trigger) > 0);
		PanelState().toast_texts.clear();
		rig.drag.active = true; rig.drag.element_id = eElTimerSteps; rig.drag.start_x = 100; rig.drag.start_y = 900;
		SInput in = MakeInput((trigger.x0 + trigger.x1) * 0.5f, (trigger.y0 + trigger.y1) * 0.5f, 1); Release(in);
		rig.Frame(in);
		rig.drag.active = false;
		CHECK(PanelState().toast_texts.size() == 1 && PanelState().toast_texts[0].find("Nothing changed") == 0);
		// The Ruler on the panel.
		const std::string before = WriteScript(rig.model.Document());
		PanelState().toast_texts.clear();
		rig.drag.active = true; rig.drag.element_id = eElRuler;
		in = MakeInput(SRig::Inspector().x0 + 100, SRig::Inspector().y1 - 20, 2); Release(in);
		rig.Frame(in);
		rig.drag.active = false;
		CHECK(WriteScript(rig.model.Document()) == before);
		CHECK(PanelState().toast_texts.size() == 1 && PanelState().toast_texts[0] == kRulerPlaceText);
	}
}

// Fix round 1 of Task 22 (review minor): the count's minus and the wait-after-landing minus floor at
// one tick, as the timer keys and the pip drag do: waitMS(15) becomes waitMS(10) (a tick of 10 ms),
// not waitMS(5); at one tick the minus is disabled and says why, and a click sends nothing.
static void minus_floors_at_one_tick()
{
	SRig rig;
	rig.model.Load("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nyaw(0); +forward\r\nwaitMS(15)\r\n"
		"waitPH(20); +jump; airborne(); -jump; ground(); waitPH(1)\r\n");
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	rig.Click(PanelState().ins_count_minus, true, false, false, 1);
	CHECK(WaitText(rig.model.Document(), 1) == "waitMS(10)");
	const char* const which[2] = { "count", "wait after landing" };
	const int rows[2] = { 1, 3 };
	for (int k = 0; k < 2; ++k)
	{
		rig.Select(rows[k]);
		rig.Frame(MakeInput(5, 5, 2 + k));
		const SRect minus = PanelState().ins_count_minus;
		CHECK(Width(minus) > 0);
		rig.model.applied.clear();
		const float x = (minus.x0 + minus.x1) * 0.5f, y = (minus.y0 + minus.y1) * 0.5f;
		for (int frame = 0; frame < 12; ++frame) rig.Frame(MakeInput(x, y, 2.1 + k + frame * 0.05));
		CHECK(rig.c.TooltipText() == "Already one tick");
		rig.Click(minus, true, false, false, 2.8 + k);
		CHECK(rig.model.applied.empty());
		if (g_test_fail) { printf("  ... the %s: %s\n", which[k], WriteScript(rig.model.Document()).c_str()); return; }
	}
}

// Fix round 1 of Task 22 (review minor, G1b-M13 had no test): a palette double click with nothing
// selected edits nothing and says how to place the element; the Ruler's says nothing (it edits no row).
static void palette_double_click_with_nothing_selected()
{
	const int elements[2] = { eElForward, eElRuler };
	const EElementTab tabs[2] = { eTabKeys, eTabMeasure };
	for (int k = 0; k < 2; ++k)
	{
		SRig rig;
		rig.view.palette_tab = tabs[k];
		rig.view.selected_nodes.clear();
		rig.Frame(MakeInput(5, 5, 0.5), false, true);
		const int t = TileIndex(elements[k]);
		CHECK(t >= 0);
		if (t < 0) return;
		const SRect tile = PanelState().pal_tile_rects[t];
		const float x = (tile.x0 + tile.x1) * 0.5f, y = (tile.y0 + tile.y1) * 0.5f;
		const std::string before = WriteScript(rig.model.Document());
		PanelState().toast_texts.clear();
		for (int frame = 0; frame < 7; ++frame)
		{
			SInput in = MakeInput(x, y, 1 + frame * 0.05);
			if (frame == 1 || frame == 4) Press(in);
			if (frame == 4) in.double_click = true;
			if (frame == 2 || frame == 5) Hold(in);
			if (frame == 3 || frame == 6) Release(in);
			rig.Frame(in, false, true);
		}
		CHECK(WriteScript(rig.model.Document()) == before && rig.model.applied.empty());
		if (k == 0) CHECK(PanelState().toast_texts.size() == 1 && PanelState().toast_texts[0] == "Select a row first, or drag the tile where it goes");
		else CHECK(PanelState().toast_texts.empty());
		CHECK(rig.view.armed_element == -1);
	}
}

// Types a text into the field at r and commits it with Enter.
static void TypeInto(SRig& rig, const SRect& r, const char* text, double t0)
{
	const float x = (r.x0 + r.x1) * 0.5f, y = (r.y0 + r.y1) * 0.5f;
	rig.Frame(MakeInput(x, y, t0));
	{ SInput in = MakeInput(x, y, t0 + 0.03); Press(in); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, t0 + 0.05); Release(in); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, t0 + 0.1); Type(in, text); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, t0 + 0.15); Key(in, eKeyEnter); rig.Frame(in); }
	rig.Frame(MakeInput(x, y, t0 + 0.2));
}

static bool ScriptHas(SRig& rig, const char* text) { return WriteScript(rig.model.Document()).find(text) != std::string::npos; }

static const char* const kThreeDecimalGate =
	"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
	"[script_event]\r\nyaw(0); +autosprint\r\nzone(0, 1, 5 | 1, 1.5, 0.1, 0, 10)\r\n";

static void pitch_field_takes_three_decimals()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	TypeInto(rig, PanelState().ins_look[0], "12.3456", 1);
	CHECK(ScriptHas(rig, "pitch(12.346)"));
	{
		SDrawLog log;
		rig.c.Draw().SetLog(&log);
		rig.Frame(MakeInput(5, 5, 0.5));
		CHECK(FindTextIn(log, "12.346", PanelState().ins_look[0]) != 0);          // the field shows what was written
		rig.c.Draw().SetLog(0);
	}
	TypeInto(rig, PanelState().ins_look[0], "-7.5", 2);
	CHECK(ScriptHas(rig, "pitch(-7.5)"));
}

static void speed_fields_take_three_decimals()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	TypeInto(rig, PanelState().ins_look[1], "0.125", 1);
	CHECK(ScriptHas(rig, "yawspeed(0.125)"));
	TypeInto(rig, PanelState().ins_look[2], "0.125", 2);
	CHECK(ScriptHas(rig, "pitchspeed(0.125)"));
}

// The speeds the inspector shows (m/s) have three decimals.
static void speeds_have_three_decimals()
{
	SRig rig;
	size_t speeds = 0, distances = 0;
	for (int node = 1; node < 5; ++node)
	{
		SDrawLog log;
		rig.c.Draw().SetLog(&log);
		rig.Select(node);
		rig.Frame(MakeInput(5, 5, 0.5));
		rig.c.Draw().SetLog(0);
		for (size_t i = 0; i < log.texts.size(); ++i)
		{
			const std::string& t = log.texts[i].text;
			if (t.size() > 3 && t.compare(t.size() - 2, 2, " m") == 0 && t.find_first_not_of("0123456789.") == t.size() - 2)      // a distance: "Jump length", "Next jump"
			{
				++distances;
				const size_t point = t.find('.');
				CHECK(point != std::string::npos && t.size() - 2 - point - 1 == 3);
			}
			if (t.size() < 6 || t.compare(t.size() - 4, 4, " m/s") != 0) continue;
			++speeds;
			const size_t dot = t.find('.');
			CHECK(dot != std::string::npos && t.size() - 4 - dot - 1 == 3 && t.find_first_not_of("0123456789.") == t.size() - 4);
		}
	}
	CHECK(speeds > 0 && distances > 0);
}

static void gate_angle_and_size_fields_take_three_decimals()
{
	SRig rig;
	rig.model.Load(kThreeDecimalGate);
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	TypeInto(rig, PanelState().ins_fields[5], "37.125", 1);
	TypeInto(rig, PanelState().ins_fields[3], "1.234", 2);
	TypeInto(rig, PanelState().ins_fields[7], "12.5", 3);
	std::vector<SNode> nodes; BuildNodes(rig.model.Document(), nodes);
	const tasg::SZone& z = rig.model.Document().items[nodes[1].wait_item].info.zone;
	CHECK(z.yaw_deg == 37.125f);
	CHECK(close_to(z.extents.x, 0.617f));
	CHECK(z.pitch_deg == 12.5f);
	if (g_test_fail) printf("  yaw %g extents.x %g pitch %g\n", z.yaw_deg, z.extents.x, z.pitch_deg);
}

static void yaw_steps_keep_three_decimals()
{
	{
		SRig rig("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n[script_event]\r\nyaw(0); +autosprint\r\nyaw(12.345); waitPH(50)\r\n");
		rig.Select(1);
		rig.Frame(MakeInput(5, 5, 0.5));
		rig.Click(PanelState().ins_yaw_step[2], true, false, false, 1);          // +0.1
		CHECK(ScriptHas(rig, "yaw(12.445)"));
		rig.Click(PanelState().ins_yaw_step[0], true, false, false, 2);          // -1
		CHECK(ScriptHas(rig, "yaw(11.445)"));
	}
	{
		SRig rig("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n[script_event]\r\nyaw(0); +autosprint\r\nyaw(179.95); waitPH(50)\r\n");
		rig.Select(1);
		rig.Frame(MakeInput(5, 5, 0.5));
		rig.Click(PanelState().ins_yaw_step[2], true, false, false, 1);
		CHECK(ScriptHas(rig, "yaw(-179.95)"));
	}
}

static void dial_writes_three_decimals()
{
	SRig rig;
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect dial = PanelState().ins_dial;
	const float cx = (dial.x0 + dial.x1) * 0.5f, cy = (dial.y0 + dial.y1) * 0.5f, radius = Width(dial) * 0.3f;
	const float a = 12.3462f * 3.14159265f / 180.f;
	const float x = cx + sinf(a) * radius, y = cy - cosf(a) * radius;
	{ SInput in = MakeInput(x, y, 1); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.05); Press(in); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.1); Hold(in); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 1.15); Release(in); rig.Frame(in); }
	float v = 0;
	CHECK(YawItemOf(rig.model.Document(), 1, &v) >= 0 && fabsf(v - 12.346f) < 0.002f);
	const std::string script = WriteScript(rig.model.Document());
	const size_t at = script.find("yaw(", script.find("yaw(0)") + 6);
	CHECK(at != std::string::npos);
	if (at != std::string::npos)
	{
		const size_t end = script.find(')', at), dot = script.find('.', at);
		CHECK(dot == std::string::npos || dot > end || end - dot - 1 <= 3);
	}
}

static void wheel_moves_last_decimal()
{
	SRig rig("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n[script_event]\r\nyaw(0); +autosprint\r\npitch(10); waitPH(50)\r\n");
	rig.Select(1);
	rig.Frame(MakeInput(5, 5, 0.5));
	rig.Frame(MakeInput(5, 5, 0.6));
	CHECK(PanelState().ins_content_h <= Height(SRig::Inspector()));          // no scroll region: the field takes the wheel
	const SRect f = PanelState().ins_look[0];
	const float x = (f.x0 + f.x1) * 0.5f, y = (f.y0 + f.y1) * 0.5f;
	rig.Frame(MakeInput(x, y, 1));
	{ SInput in = MakeInput(x, y, 1.05); in.wheel = 1; rig.Frame(in); }
	rig.Frame(MakeInput(x, y, 1.1));
	CHECK(ScriptHas(rig, "pitch(10.001)"));
}

// ---------------------------------------------------------------------------------------------
// Lift tokens (design 2026-11-21-tas-elevator, 9; plan Task 6)
// ---------------------------------------------------------------------------------------------
// node 0: the start; 1: waitPH(60); 2 velH; 3 velV; 4 liftprimer; 5 liftbounce (written with a
// decimal the canonical text drops); 6 liftaccel; 7 liftexit; 8 waitPH(5).
static const char* const kLiftScript =
	"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
	"[script_event]\r\n+crouch;+forward;waitPH(60);\r\nvelH(>=1);\r\nvelV(<=0);\r\nliftprimer(forward, back);\r\nliftbounce(back, 10, 0.020, 0.01);\r\n"
	"liftaccel(back, 10);\r\nliftexit();\r\nwaitPH(5);\r\n";

// The rectangle the inspector drew last frame for the lift control of that widget name (empty when none).
static SRect LiftControl(const char* name)
{
	const SPanelState& s = PanelState();
	for (size_t i = 0; i < s.ins_lift_names.size() && i < s.ins_lift_rects.size(); ++i) if (s.ins_lift_names[i] == name) return s.ins_lift_rects[i];
	return MakeRect(0, 0, 0, 0);
}

// The eight tiles after Ground and before Loading stage (Lift primer fast and Lift turn before Lift exit, design
// 2026-12-04-tas-elevator-optimizations, 11), their default texts, and a drop on a node.
static void lift_tiles_on_the_triggers_tab()
{
	static const int kIds[8] = { eElSpeedH, eElSpeedV, eElLiftPrimer, eElLiftBounce, eElLiftAccel, eElLiftPrimerFast, eElLiftTurn, eElLiftExit };
	static const char* const kLabels[8] = { "Speed H", "Speed V", "Lift primer", "Lift bounce", "Lift accel", "Lift primer fast", "Lift turn", "Lift exit" };
	static const char* const kTexts[8] = { "velH(>=1)", "velV(<=0)", "liftprimer(forward, back)", "liftbounce(back, 10, 0.02, 0.01)", "liftaccel(back, 10)",
		"liftprimerfast(forward, back)", "liftturn(0)", "liftexit()" };
	static const char* const kTitles[8] = { "Speed H >= 1", "Speed V <= 0", "Lift primer forward > back", "Lift bounce x10 +0.02 -0.01", "Lift accel to 10",
		"Lift primer fast forward > back", "Lift turn to 0", "Lift exit" };
	CHECK(eElSpeedH == eElGround + 1 && eElLiftExit + 1 == eElLoadingStage);
	for (int k = 1; k < 8; ++k) CHECK(kIds[k] == kIds[k - 1] + 1);
	const SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	for (int k = 0; k < 8; ++k)
	{
		const SElement& e = Element(kIds[k]);
		CHECK(e.id == kIds[k] && e.tab == eTabTriggers && !strcmp(e.label, kLabels[k]) && !e.ends_prediction && ElementIsTrigger(kIds[k]));
		CHECK(ElementTokenText(kIds[k]) == kTexts[k]);
		const tasg::STokenInfo info = tasg::Classify(kTexts[k]);
		CHECK(info.kind == tasg::eTokWait && info.has_lift && tasg::FormatLiftText(info) == kTexts[k]);
		std::vector<SEdit> edits;
		ElementEditsOnNode(kIds[k], doc, 1, view, 1, edits);
		CHECK(edits.size() == 1 && edits[0].kind == eEditInsertNode && edits[0].a == 1 && edits[0].text == kTexts[k]);
		SDocument copy = doc;
		CHECK(ApplyAll(copy, edits));
		CHECK(NodeCount(copy) == NodeCount(doc) + 1);
		int waits_before = 0, waits_after = 0;
		for (size_t i = 0; i < doc.items.size(); ++i) if (doc.items[i].kind == eItemWait) ++waits_before;
		for (size_t i = 0; i < copy.items.size(); ++i) if (copy.items[i].kind == eItemWait) ++waits_after;
		CHECK(waits_after == waits_before + 1);
		CHECK(WaitText(copy, 1) == "waitPH(50)" && WaitText(copy, 2) == kTexts[k]);
		std::vector<SNode> nodes; BuildNodes(copy, nodes);
		if (nodes.size() > 2 && nodes[2].wait_item >= 0) CHECK(view_detail::wait_title(copy.items[nodes[2].wait_item]) == kTitles[k]);
		if (g_test_fail) { printf("  tile %s\n", kLabels[k]); return; }
	}
}

// The level change tile: after Loading stage, the token text, no end of prediction, a wait the grammar knows.
static void level_change_tile()
{
	CHECK(eElLevelChange == eElLoadingStage + 1 && eElLiftExit + 1 == eElLoadingStage);
	const SElement& e = Element(eElLevelChange);
	CHECK(e.id == eElLevelChange && e.tab == eTabTriggers && !strcmp(e.label, "Level change") && !e.ends_prediction && ElementIsTrigger(eElLevelChange));
	CHECK(ElementTokenText(eElLevelChange) == "levelchange(1)");
	const SDocument doc = Doc();
	SViewState view; DefaultViewState(view);
	std::vector<SEdit> edits;
	ElementEditsOnNode(eElLevelChange, doc, 1, view, 1, edits);
	CHECK(edits.size() == 1 && edits[0].kind == eEditInsertNode && tasg::Classify(edits[0].text).opcode == 231);
}

// Selects node, draws a frame with a log; the log is the caller's.
static void LiftFrame(SRig& rig, int node, SDrawLog& log, double t)
{
	rig.Select(node);
	rig.c.Draw().SetLog(&log);
	rig.Frame(MakeInput(5, 5, t));
	rig.c.Draw().SetLog(0);
}

// The inspector of a level change row shows one Yes/No button, which sends eEditSetValue 0 or 1.
static void level_change_inspector_button()
{
	static const char* const kScript =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\n+forward;waitPH(60);\r\nlevelchange(1);\r\nwaitPH(5);\r\n";
	SRig rig(kScript);
	double t = 1;
	rig.Select(2); rig.Frame(MakeInput(5, 5, t));
	{ SDrawLog log; LiftFrame(rig, 2, log, t += 1); CHECK(FindTextIn(log, "Yes", LiftControl("level change answer")) != 0); }
	rig.model.applied.clear();
	rig.Click(LiftControl("level change answer"), true, false, false, t += 1);
	CHECK(rig.model.applied.size() == 1 && rig.model.applied[0].kind == eEditSetValue && rig.model.applied[0].value == 0.f);
	CHECK(ScriptHas(rig, "levelchange(0);"));
	rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("level change answer"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "levelchange(1);"));
}

// Every lift row shows its fields by name, with the token's values; liftexit shows none.
static void lift_inspector_shows_the_fields()
{
	SRig rig(kLiftScript);
	struct SRow { int node; const char* names[15]; };
	static const SRow kRows[5] = {
		{ 2, { "lift op", "lift value", 0 } },
		{ 3, { "lift op", "lift value", 0 } },
		{ 4, { "lift key F", "lift key B", "lift key L", "lift key R", "lift opposite F", "lift opposite B", "lift opposite L", "lift opposite R", "lift lead", "lift extra", "lift start on", "lift start", 0 } },
		{ 5, { "lift key F", "lift key B", "lift key L", "lift key R", "lift count", "lift ceiling on", "lift ceiling", "lift up", "lift down", 0 } },
		{ 6, { "lift key F", "lift key B", "lift key L", "lift key R", "lift target", "lift floor on", "lift floor", "lift cap on", "lift cap", "lift final on", "lift final", "lift ceiling on", "lift ceiling", "lift lazy", 0 } },
	};
	for (int r = 0; r < 5; ++r)
	{
		SDrawLog log;
		LiftFrame(rig, kRows[r].node, log, 1 + r);
		int count = 0;
		for (int k = 0; kRows[r].names[k]; ++k, ++count)
		{
			const SRect box = LiftControl(kRows[r].names[k]);
			CHECK(Width(box) > 0 && Contains(SRig::Inspector(), box.x0 + 1, box.y0 + 1));
			if (Width(box) <= 0) printf("  node %d: no control %s\n", kRows[r].node, kRows[r].names[k]);
		}
		CHECK((int)PanelState().ins_lift_names.size() == count);
	}
	// The values: velH's comparison and value, the primer's keys, the bounce's numbers, the accel's target.
	{
		SDrawLog log; LiftFrame(rig, 2, log, 10);
		CHECK(FindTextIn(log, ">=", LiftControl("lift op")) != 0 && FindTextIn(log, "1.000", LiftControl("lift value")) != 0);
	}
	{
		SDrawLog log; LiftFrame(rig, 3, log, 11);
		CHECK(FindTextIn(log, "<=", LiftControl("lift op")) != 0 && FindTextIn(log, "0.000", LiftControl("lift value")) != 0);
	}
	{
		SDrawLog log; LiftFrame(rig, 5, log, 12);
		CHECK(FindTextIn(log, "10", LiftControl("lift count")) != 0 && FindTextIn(log, "0.020", LiftControl("lift up")) != 0 && FindTextIn(log, "0.010", LiftControl("lift down")) != 0);
	}
	{
		SDrawLog log; LiftFrame(rig, 6, log, 13);
		CHECK(FindTextIn(log, "10.000", LiftControl("lift target")) != 0);
		CHECK(FindTextIn(log, "B", LiftControl("lift key B")) != 0);
		// The key set's buttons: B is on (the keys' fill), F is not.
		CHECK(CountFills(log, kCatKeys, LiftControl("lift key B")) >= 1 && CountFills(log, kCatKeys, LiftControl("lift key F")) == 0);
	}
	// liftexit: no field; the row of a timer neither.
	{
		SDrawLog log; LiftFrame(rig, 7, log, 14);
		CHECK(PanelState().ins_lift_names.empty() && PanelState().ins_lift_rects.empty());
		LiftFrame(rig, 1, log, 15);
		CHECK(PanelState().ins_lift_names.empty());
	}
}

// One edit, its canonical text, and one undo back to the bytes before it.
static bool LiftEditOnce(SRig& rig, const std::string& before, const char* want)
{
	const bool ok = ScriptHas(rig, want);
	if (!ok) printf("  wanted %s in:\n%s\n", want, WriteScript(rig.model.Document()).c_str());
	CHECK(ok);
	CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);
	return ok;
}

static void lift_inspector_edits()
{
	SRig rig(kLiftScript);
	const std::string before = WriteScript(rig.model.Document());
	CHECK(before.find("liftbounce(back, 10, 0.020, 0.01);") != std::string::npos);
	double t = 1;
	// liftaccel: the target.
	rig.Select(6); rig.Frame(MakeInput(5, 5, t));
	TypeInto(rig, LiftControl("lift target"), "12", t += 1);
	LiftEditOnce(rig, before, ";\r\nliftaccel(back, 12);");
	// The cap switched on starts at 0, set to 6, switched off again: three undo steps.
	rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift cap on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, cap=0);"));
	TypeInto(rig, LiftControl("lift cap"), "6", t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, cap=6);"));
	rig.Click(LiftControl("lift cap on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10);"));
	CHECK(rig.model.Undo() && ScriptHas(rig, "liftaccel(back, 10, cap=6);"));
	CHECK(rig.model.Undo() && ScriptHas(rig, "liftaccel(back, 10, cap=0);"));
	CHECK(rig.model.Undo() && WriteScript(rig.model.Document()) == before);
	// Floor and final start at the target; with the cap the order is floor=, cap=, final=.
	rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift final on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, final=10);"));
	TypeInto(rig, LiftControl("lift final"), "41.5", t += 1);
	rig.Click(LiftControl("lift floor on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, floor=10, final=41.5);"));
	TypeInto(rig, LiftControl("lift floor"), "0.63", t += 1);
	rig.Click(LiftControl("lift cap on"), true, false, false, t += 1);
	TypeInto(rig, LiftControl("lift cap"), "11.5", t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, floor=0.63, cap=11.5, final=41.5);"));
	rig.Click(LiftControl("lift floor on"), true, false, false, t += 1);
	rig.Click(LiftControl("lift final on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, cap=11.5);"));
	for (int k = 0; k < 8; ++k) CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);
	// The key set: back plus moveright.
	rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift key R"), true, false, false, t += 1);
	LiftEditOnce(rig, before, "liftaccel(back+moveright, 10);");
	// liftprimer: lead 16, then extra 2.
	rig.Select(4); rig.Frame(MakeInput(5, 5, t += 1));
	TypeInto(rig, LiftControl("lift lead"), "16", t += 1);
	CHECK(ScriptHas(rig, "liftprimer(forward, back, lead=16);"));
	TypeInto(rig, LiftControl("lift extra"), "2", t += 1);
	CHECK(ScriptHas(rig, "liftprimer(forward, back, lead=16, extra=2);"));
	CHECK(rig.model.Undo() && ScriptHas(rig, "liftprimer(forward, back, lead=16);"));
	CHECK(rig.model.Undo() && WriteScript(rig.model.Document()) == before);
	// liftbounce: count 14, up 0.005, down 0.
	rig.Select(5); rig.Frame(MakeInput(5, 5, t += 1));
	TypeInto(rig, LiftControl("lift count"), "14", t += 1);
	CHECK(ScriptHas(rig, "liftbounce(back, 14, 0.02, 0.01);"));
	TypeInto(rig, LiftControl("lift up"), "0.005", t += 1);
	TypeInto(rig, LiftControl("lift down"), "0", t += 1);
	CHECK(ScriptHas(rig, "liftbounce(back, 14, 0.005, 0);"));
	for (int k = 0; k < 3; ++k) CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);
	// velH: the comparison stepped once, then its value 5.
	rig.Select(2); rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift op"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "velH(<=1);"));
	TypeInto(rig, LiftControl("lift value"), "5", t += 1);
	CHECK(ScriptHas(rig, "velH(<=5);"));
	CHECK(rig.model.Undo() && ScriptHas(rig, "velH(<=1);"));
	CHECK(rig.model.Undo() && WriteScript(rig.model.Document()) == before);
	// velV: the value -16.
	rig.Select(3); rig.Frame(MakeInput(5, 5, t += 1));
	TypeInto(rig, LiftControl("lift value"), "-16", t += 1);
	LiftEditOnce(rig, before, "velV(<=-16);");
	CHECK(!rig.model.CanUndo());
}

// The new lift forms (design 2026-12-04-tas-elevator-optimizations, 11): liftaccel's lazy switch writes lazyheight=
// in place of the target and takes it out again; an edit of liftprimerfast keeps the function; liftturn's yaw
// field and its optional key.
static void lift_new_forms_inspector_edits()
{
	static const char* const kNewFormsScript =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\n+crouch;+forward;waitPH(60);\r\nliftaccel(back, 10);\r\nliftprimerfast(forward, back);\r\nliftturn(0);\r\nwaitPH(5);\r\n";
	SRig rig(kNewFormsScript);
	const std::string before = WriteScript(rig.model.Document());
	double t = 1;
	// liftaccel: lazy on, then off.
	rig.Select(2); rig.Frame(MakeInput(5, 5, t));
	CHECK(Width(LiftControl("lift lazy")) > 0);
	rig.Click(LiftControl("lift lazy"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, lazyheight=10);"));
	rig.Click(LiftControl("lift lazy"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10);"));
	CHECK(rig.model.Undo() && ScriptHas(rig, "liftaccel(back, lazyheight=10);"));
	CHECK(rig.model.Undo() && WriteScript(rig.model.Document()) == before);
	// liftprimerfast: the key set gains moveleft, the opposite gains moveright, lead switched on; the function stays.
	rig.Select(3); rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift key L"), true, false, false, t += 1);
	LiftEditOnce(rig, before, "liftprimerfast(forward+moveleft, back);");
	rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift opposite R"), true, false, false, t += 1);
	LiftEditOnce(rig, before, "liftprimerfast(forward, back+moveright);");
	rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift lead on"), true, false, false, t += 1);
	LiftEditOnce(rig, before, "liftprimerfast(forward, back, lead=18);");
	rig.Frame(MakeInput(5, 5, t += 1));
	TypeInto(rig, LiftControl("lift extra"), "2", t += 1);
	LiftEditOnce(rig, before, "liftprimerfast(forward, back, extra=2);");
	// liftturn: the yaw 6.74, then the key switched on (back) and off.
	rig.Select(4); rig.Frame(MakeInput(5, 5, t += 1));
	TypeInto(rig, LiftControl("lift yaw"), "6.74", t += 1);
	CHECK(ScriptHas(rig, "liftturn(6.74);"));
	rig.Click(LiftControl("lift turn key on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftturn(6.74, key=back);"));
	rig.Click(LiftControl("lift turn key F"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftturn(6.74, key=forward+back);"));
	rig.Click(LiftControl("lift turn key on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftturn(6.74);"));
	for (int k = 0; k < 4; ++k) CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);
}

// liftprimer start= (ruling S-61): the On/Off switch writes start=0 and takes it out again. A cap edit of a
// stage that is not chained to the stage before (it warns, ruling S-63) is applied like any other edit.
static void lift_primer_start_and_chain_warning()
{
	SRig rig(kLiftScript);
	const std::string before = WriteScript(rig.model.Document());
	double t = 1;
	rig.Select(4); rig.Frame(MakeInput(5, 5, t));
	rig.Click(LiftControl("lift start on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftprimer(forward, back, start=0);"));
	rig.Click(LiftControl("lift start on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftprimer(forward, back);"));
	CHECK(rig.model.Undo() && ScriptHas(rig, "liftprimer(forward, back, start=0);"));
	CHECK(rig.model.Undo() && WriteScript(rig.model.Document()) == before);

	static const char* const kChainScript =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\n+crouch;+forward;waitPH(60);\r\nliftaccel(back, 3);\r\nvelH(>=0);\r\nliftaccel(back, 5, cap=1.5);\r\nwaitPH(5);\r\n";
	SRig chain(kChainScript);
	const std::string chain_before = WriteScript(chain.model.Document());
	chain.Select(4); chain.Frame(MakeInput(5, 5, t += 1));
	PanelState().toast_texts.clear();
	TypeInto(chain, LiftControl("lift cap"), "2", t += 1);
	CHECK(ScriptHas(chain, "liftaccel(back, 5, cap=2);"));
	CHECK(WriteScript(chain.model.Document()) != chain_before);
	bool not_changed = false;
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) if (PanelState().toast_texts[i].find("Not changed") != std::string::npos) not_changed = true;
	CHECK(!not_changed);
}

// ceiling y (ruling S-73): liftaccel's row of its own switches on at the target, liftbounce's cell right of the count at 0;
// switched off the argument goes away. A floor above the ceiling is refused by the grammar: no edit, a toast.
static void lift_ceiling_edits()
{
	SRig rig(kLiftScript);
	const std::string before = WriteScript(rig.model.Document());
	double t = 1;
	rig.Select(6); rig.Frame(MakeInput(5, 5, t));
	rig.Click(LiftControl("lift ceiling on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, ceiling=10);"));
	rig.Click(LiftControl("lift ceiling on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10);"));
	CHECK(rig.model.Undo() && ScriptHas(rig, "liftaccel(back, 10, ceiling=10);"));
	CHECK(rig.model.Undo() && WriteScript(rig.model.Document()) == before);
	// The canonical order: floor=, cap=, final=, ceiling=.
	rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift ceiling on"), true, false, false, t += 1);
	TypeInto(rig, LiftControl("lift ceiling"), "11.5", t += 1);
	rig.Click(LiftControl("lift floor on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, floor=10, ceiling=11.5);"));
	// A floor above the ceiling is not made.
	PanelState().toast_texts.clear();
	TypeInto(rig, LiftControl("lift floor"), "12", t += 1);
	CHECK(ScriptHas(rig, "liftaccel(back, 10, floor=10, ceiling=11.5);"));
	bool not_changed = false;
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) if (PanelState().toast_texts[i].find("Not changed: ") == 0) not_changed = true;
	CHECK(not_changed);
	for (int k = 0; k < 3; ++k) CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);
	// liftbounce: switched on at 0, then off again.
	rig.Select(5); rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift ceiling on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftbounce(back, 10, 0.02, 0.01, ceiling=0);"));
	TypeInto(rig, LiftControl("lift ceiling"), "0.95", t += 1);
	CHECK(ScriptHas(rig, "liftbounce(back, 10, 0.02, 0.01, ceiling=0.95);"));
	rig.Click(LiftControl("lift ceiling on"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "liftbounce(back, 10, 0.02, 0.01);"));
	for (int k = 0; k < 3; ++k) CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);
	CHECK(!rig.model.CanUndo());
}

// The comparison steps through >=, <=, >, < and back.
static void lift_comparison_steps()
{
	SRig rig(kLiftScript);
	double t = 1;
	rig.Select(3); rig.Frame(MakeInput(5, 5, t));
	static const char* const kAfter[4] = { "velV(>0);", "velV(<0);", "velV(>=0);", "velV(<=0);" };
	for (int k = 0; k < 4; ++k)
	{
		rig.Click(LiftControl("lift op"), true, false, false, t += 1);
		CHECK(ScriptHas(rig, kAfter[k]));
	}
}

// The comparison button skips a comparison the gate refuses for the value: velH(>0) goes to velH(>=0) in one
// eEditSetItem without a toast (< is refused for 0), one undo gives the bytes back; velV(>0) still goes to <.
static void lift_comparison_skips_refused()
{
	static const char* const kSkipScript =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
		"[script_event]\r\n+crouch;+forward;waitPH(60);\r\nvelH(>0);\r\nvelV(>0);\r\nwaitPH(5);\r\n";
	SRig rig(kSkipScript);
	const std::string before = WriteScript(rig.model.Document());
	double t = 1;
	rig.Select(2); rig.Frame(MakeInput(5, 5, t));
	{ SDrawLog log; LiftFrame(rig, 2, log, t += 1); CHECK(FindTextIn(log, ">", LiftControl("lift op")) != 0 && FindTextIn(log, "0.000", LiftControl("lift value")) != 0); }
	rig.model.applied.clear();
	PanelState().toast_texts.clear();
	rig.Click(LiftControl("lift op"), true, false, false, t += 1);
	CHECK(rig.model.applied.size() == 1 && !rig.model.applied.empty() && rig.model.applied[0].kind == eEditSetItem);
	CHECK(ScriptHas(rig, "velH(>=0);"));
	CHECK(PanelState().toast_texts.empty());
	CHECK(rig.model.Undo() && WriteScript(rig.model.Document()) == before);
	CHECK(!rig.model.CanUndo());
	rig.Select(3); rig.Frame(MakeInput(5, 5, t += 1));
	rig.Click(LiftControl("lift op"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "velV(<0);"));
}

// A drag of a lift number is one undo step, previewed interactively.
static void lift_number_drag_is_one_group()
{
	SRig rig(kLiftScript);
	rig.Select(6);
	rig.Frame(MakeInput(5, 5, 0.5));
	const SRect field = LiftControl("lift target");
	CHECK(Width(field) > 0);
	const std::string before = WriteScript(rig.model.Document());
	const float x = (field.x0 + field.x1) * 0.5f, y = (field.y0 + field.y1) * 0.5f;
	for (int frame = 0; frame < 8; ++frame)
	{
		SInput in = MakeInput(x + (frame >= 2 ? (frame - 1) * 10.f : 0.f), y, 1 + frame * 0.05);
		if (frame == 1) Press(in);
		else if (frame >= 2 && frame < 7) Hold(in);
		else if (frame == 7) Release(in);
		rig.Frame(in);
		if (frame >= 3 && frame < 7) CHECK(rig.model.Interactive());
	}
	rig.Frame(MakeInput(5, 5, 2));
	CHECK(!rig.model.Interactive());
	CHECK(WriteScript(rig.model.Document()) != before && !ScriptHas(rig, "liftaccel(back, 10);"));
	CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);
	CHECK(!rig.model.CanUndo());
}

// Refused edits send nothing, the document keeps its bytes, the field shows the document's value; a
// read-only document sends nothing; an untouched field keeps the token's bytes.
static void lift_refused_edits_send_nothing()
{
	SRig rig(kLiftScript);
	const std::string before = WriteScript(rig.model.Document());
	double t = 1;
	// The last key of a key set switched off.
	rig.Select(4); rig.Frame(MakeInput(5, 5, t));
	rig.model.applied.clear();
	rig.Click(LiftControl("lift opposite B"), true, false, false, t += 1);
	CHECK(rig.model.applied.empty() && WriteScript(rig.model.Document()) == before);
	// A count of 0: refused, the field shows 10 again.
	rig.Select(5); rig.Frame(MakeInput(5, 5, t += 1));
	TypeInto(rig, LiftControl("lift count"), "0", t += 1);
	CHECK(rig.model.applied.empty() && WriteScript(rig.model.Document()) == before);
	{ SDrawLog log; LiftFrame(rig, 5, log, t += 1); CHECK(FindTextIn(log, "10", LiftControl("lift count")) != 0); }
	// velH with comparison < and value 0: from velH(>=1) the value 0, then the comparison to >; the next click
	// skips the refused < and gives >= (lift_comparison_skips_refused has the details).
	rig.Select(2); rig.Frame(MakeInput(5, 5, t += 1));
	TypeInto(rig, LiftControl("lift value"), "0", t += 1);
	CHECK(ScriptHas(rig, "velH(>=0);"));
	rig.Click(LiftControl("lift op"), true, false, false, t += 1);
	rig.Click(LiftControl("lift op"), true, false, false, t += 1);
	CHECK(ScriptHas(rig, "velH(>0);"));
	rig.model.applied.clear();
	rig.Click(LiftControl("lift op"), true, false, false, t += 1);
	CHECK(rig.model.applied.size() == 1 && ScriptHas(rig, "velH(>=0);"));
	{ SDrawLog log; LiftFrame(rig, 2, log, t += 1); CHECK(FindTextIn(log, ">=", LiftControl("lift op")) != 0); }
	for (int k = 0; k < 4; ++k) CHECK(rig.model.Undo());
	CHECK(WriteScript(rig.model.Document()) == before);
	// An untouched field: a click in and a click elsewhere keep the bytes (0.020 stays as written).
	rig.Select(5); rig.Frame(MakeInput(5, 5, t += 1));
	rig.model.applied.clear();
	rig.Click(LiftControl("lift up"), true, false, false, t += 1);
	rig.Click(MakeRect(4, 4, 2, 2), true, false, false, t += 1);
	CHECK(rig.model.applied.empty() && WriteScript(rig.model.Document()) == before);
	// Read-only: nothing is sent.
	rig.model.SetReadOnly("open in another editor");
	rig.Select(6); rig.Frame(MakeInput(5, 5, t += 1));
	rig.model.applied.clear();
	rig.Click(LiftControl("lift key R"), true, false, false, t += 1);
	rig.Click(LiftControl("lift cap on"), true, false, false, t += 1);
	TypeInto(rig, LiftControl("lift target"), "12", t += 1);
	CHECK(rig.model.applied.empty() && WriteScript(rig.model.Document()) == before);
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("lift_tiles_on_the_triggers_tab", lift_tiles_on_the_triggers_tab);
	run("level_change_tile", level_change_tile);
	run("level_change_inspector_button", level_change_inspector_button);
	run("lift_inspector_shows_the_fields", lift_inspector_shows_the_fields);
	run("lift_inspector_edits", lift_inspector_edits);
	run("lift_primer_start_and_chain_warning", lift_primer_start_and_chain_warning);
	run("lift_new_forms_inspector_edits", lift_new_forms_inspector_edits);
	run("lift_ceiling_edits", lift_ceiling_edits);
	run("lift_comparison_steps", lift_comparison_steps);
	run("lift_comparison_skips_refused", lift_comparison_skips_refused);
	run("lift_number_drag_is_one_group", lift_number_drag_is_one_group);
	run("lift_refused_edits_send_nothing", lift_refused_edits_send_nothing);
	run("untouched_number_fields_send_nothing", untouched_number_fields_send_nothing);
	run("minus_floors_at_one_tick", minus_floors_at_one_tick);
	run("palette_double_click_with_nothing_selected", palette_double_click_with_nothing_selected);
	run("minor_findings_of_the_review", minor_findings_of_the_review);
	run("gate_width_and_pitch_are_always_there", gate_width_and_pitch_are_always_there);
	run("jump_dropped_on_the_start_inspector_gets_its_lead", jump_dropped_on_the_start_inspector_gets_its_lead);
	run("content_keeps_its_width_with_a_scroll_bar", content_keeps_its_width_with_a_scroll_bar);
	run("numbers_are_always_in_view", numbers_are_always_in_view);
	run("ticks_after_landing_label_fits_at_720", ticks_after_landing_label_fits_at_720);
	run("strafebot_off_is_not_lit", strafebot_off_is_not_lit);
	run("minus_at_zero_is_disabled", minus_at_zero_is_disabled);
	run("keypad_edit_carries_ambient", keypad_edit_carries_ambient);
	run("dial_held_still_sends_nothing", dial_held_still_sends_nothing);
	run("refused_edit_shows_the_documents_text", refused_edit_shows_the_documents_text);
	run("read_only_sends_nothing", read_only_sends_nothing);
	run("strafebot_control_edits", strafebot_control_edits);
	run("strafebot_click_on_the_shown_state_is_no_edit", strafebot_click_on_the_shown_state_is_no_edit);
	run("strafebot_click_says_what_it_did", strafebot_click_says_what_it_did);
	run("strafebot_click_counts_split_jumps", strafebot_click_counts_split_jumps);
	run("strafebot_switch_shows_the_state_the_node_runs_with", strafebot_switch_shows_the_state_the_node_runs_with);
	run("strafebot_caption_is_converted", strafebot_caption_is_converted);
	run("chips_are_listed_and_removed", chips_are_listed_and_removed);
	run("timer_count_buttons", timer_count_buttons);
	run("console_element_opens_its_text", console_element_opens_its_text);
	run("jump_chain_is_contiguous", jump_chain_is_contiguous);
	run("split_in_world_stands_like_a_gate", split_in_world_stands_like_a_gate);
	run("hold_on_plain_row_before_a_run", hold_on_plain_row_before_a_run);
	run("keypad_from_here_and_no_silent_click", keypad_from_here_and_no_silent_click);
	run("chip_reorder_by_drag", chip_reorder_by_drag);
	run("jump_row_lists_take_off_and_landing", jump_row_lists_take_off_and_landing);
	run("ticks_after_landing", ticks_after_landing);
	run("yaw_step_buttons", yaw_step_buttons);
	run("cp1251_round_trip", cp1251_round_trip);
	run("inspector_drop_selects_the_new_row", inspector_drop_selects_the_new_row);
	run("refusal_in_the_middle_of_a_chain", refusal_in_the_middle_of_a_chain);
	run("unchanged_number_sends_nothing", unchanged_number_sends_nothing);
	run("free_text_commits_on_a_click_elsewhere", free_text_commits_on_a_click_elsewhere);
	run("palette_double_click_leaves_nothing_armed", palette_double_click_leaves_nothing_armed);
	run("label_is_utf8_in_the_document", label_is_utf8_in_the_document);
	run("gate_fields_are_full_sizes", gate_fields_are_full_sizes);
	run("text_outside_the_code_page_is_left_alone", text_outside_the_code_page_is_left_alone);
	run("elements_cover_the_language", elements_cover_the_language);
	run("element_on_node_edits", element_on_node_edits);
	run("trigger_dropped_on_inspector_row_replaces_wait", trigger_dropped_on_inspector_row_replaces_wait);
	run("measure_elements_write_editor_values", measure_elements_write_editor_values);
	run("element_in_world_edits", element_in_world_edits);
	run("inspector_yaw_buttons", inspector_yaw_buttons);
	run("inspector_keypad_toggles", inspector_keypad_toggles);
	run("inspector_number_drag_is_one_group", inspector_number_drag_is_one_group);
	run("palette_click_and_drag", palette_click_and_drag);
	run("written_values_are_the_shown_decimals", written_values_are_the_shown_decimals);
	run("pitch_field_takes_three_decimals", pitch_field_takes_three_decimals);
	run("speed_fields_take_three_decimals", speed_fields_take_three_decimals);
	run("speeds_have_three_decimals", speeds_have_three_decimals);
	run("gate_angle_and_size_fields_take_three_decimals", gate_angle_and_size_fields_take_three_decimals);
	run("yaw_steps_keep_three_decimals", yaw_steps_keep_three_decimals);
	run("dial_writes_three_decimals", dial_writes_three_decimals);
	run("wheel_moves_last_decimal", wheel_moves_last_decimal);
	return finish();
}
