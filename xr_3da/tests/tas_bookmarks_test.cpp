// Standalone unit test of the camera bookmark keys of plan 3 Task 24 (spec 11.7, 15; not part of any
// vcxproj): Ctrl+F1 to Ctrl+F4 store the shell's camera as camera_<n> in the script's [editor]
// section, F1 to F4 put the camera there in free mode; the keys are in the editor's own key table,
// with ids and titles of their own, and the stored values leave the path as it is. Build:
//   build_test.bat tas_bookmarks_test      (writes intermediate\tas_tests_bin\tas_bookmarks_test.exe)
// The last line of a passing run is "all ok".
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
#include <map>
#include "tas_fake_model.h"
#include "tas_test_util.h"
#include "tas_shell_driver.h"

using namespace tased;
using namespace tased::ui;
using namespace tas_test;
using namespace tas_shell;

static SAtlas g_atlas;

static std::string EditorValue(const IEditorModel& m, const char* key)
{
	const SDocument& doc = m.Document();
	for (size_t i = 0; i < doc.editor.size(); ++i) if (doc.editor[i].first == key) return doc.editor[i].second;
	return std::string();
}

static void bookmark_keys_in_the_table()
{
	SKeyTable keys;
	DefaultKeys(keys);
	const char* ids[8] = { "camera_bookmark_1", "camera_bookmark_2", "camera_bookmark_3", "camera_bookmark_4",
	                       "save_camera_bookmark_1", "save_camera_bookmark_2", "save_camera_bookmark_3", "save_camera_bookmark_4" };
	const char* names[4] = { "kF1", "kF2", "kF3", "kF4" };
	for (int k = 0; k < 8; ++k)
	{
		const EEditorAction a = (EEditorAction)(eActBookmarkLoad1 + k);
		CHECK(strcmp(ActionInfo(a).id, ids[k]) == 0);
		CHECK(ActionInfo(a).ctrl == (k >= 4) && !ActionInfo(a).hold);
		CHECK(keys.key[a][0] == names[k % 4]);
		CHECK(ActionForKey(keys, names[k % 4], k >= 4) == a);              // F2 recalls, Ctrl+F2 saves
	}
	// The key file names them, and a file written before them still gets their defaults.
	const std::string text = WriteKeys(keys);
	CHECK(text.find("save_camera_bookmark_3 kF3") != std::string::npos && text.find("camera_bookmark_4 kF4") != std::string::npos);
	SKeyTable old;
	CHECK(ParseKeys("play_pause kP\r\n", old));
	CHECK(old.key[eActBookmarkLoad2][0] == "kF2" && old.key[eActBookmarkSave2][0] == "kF2");
	// Rebinding F1 to another action of the plain set moves it there; the Ctrl set keeps its F1.
	BindKey(old, eActFocus, 1, "kF1");
	CHECK(old.key[eActBookmarkLoad1][0].empty() && old.key[eActBookmarkSave1][0] == "kF1");
}

// A bookmark keeps the camera angles to three decimals.
static void bookmark_keeps_three_decimals()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	d.shell.View().camera = eCameraFree;
	SCameraPose p = d.shell.Camera().Pose();
	p.yaw = 12.3456f * 3.14159265f / 180.f; p.pitch = -7.25f * 3.14159265f / 180.f;
	d.shell.Camera().SetPose(p);
	d.Idle(1);
	d.Key("kF3", true);
	const std::string v = EditorValue(model, "camera_3");
	CHECK(v.size() >= 14 && v.substr(v.size() - 14) == ",12.346,-7.250");
	if (g_test_fail) printf("  %s\n", v.c_str());
}

static void ctrl_f_saves_f_recalls()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	const unsigned revision = model.PathRevision();
	// A free camera at a pose of the test's choosing, stored as bookmark 2.
	d.shell.View().camera = eCameraFree;
	SCameraPose p = d.shell.Camera().Pose();
	p.position.x = 12.5f; p.position.y = 24.f; p.position.z = 36.f; p.yaw = 40.f * 3.14159265f / 180.f; p.pitch = 12.f * 3.14159265f / 180.f;
	d.shell.Camera().SetPose(p);
	d.Idle(1);
	d.Key("kF2", true);
	CHECK(EditorValue(model, "camera_2") == "12.500,24.000,36.000,40.000,12.000");
	CHECK(model.PathRevision() == revision);                                   // no new run
	// Elsewhere, in follow: F2 puts the camera back, in free mode.
	d.shell.View().camera = eCameraFollow;
	d.Idle(5);
	CHECK(fabsf(d.shell.Camera().Pose().position.x - 12.5f) > 0.5f);
	d.Key("kF2");
	d.Idle(1);
	CHECK(d.shell.View().camera == eCameraFree);
	const SCameraPose& q = d.shell.Camera().Pose();
	CHECK(fabsf(q.position.x - 12.5f) < 1e-3f && fabsf(q.position.y - 24.f) < 1e-3f && fabsf(q.position.z - 36.f) < 1e-3f);
	CHECK(fabsf(q.yaw - p.yaw) < 1e-4f && fabsf(q.pitch - p.pitch) < 1e-4f);
	// A bookmark that was never stored says so and leaves the camera.
	std::string text, error;
	CHECK(!d.shell.LoadBookmark(3, text, error) && error == "No camera bookmark 3");
	CHECK(fabsf(d.shell.Camera().Pose().position.x - 12.5f) < 1e-3f);
	// A read-only script refuses the bookmark.
	model.SetReadOnly("test");
	CHECK(!d.shell.SaveBookmark(1, text, error) && !error.empty());
	CHECK(EditorValue(model, "camera_1").empty());
}

// Q8 of play test 2: a camera bookmark is a step of its own. One undo takes back the bookmark only, a
// second the edit before it; a redo brings them back in order.
static int YawItem(const IEditorModel& m)
{
	const SDocument& doc = m.Document();
	for (size_t i = 0; i < doc.items.size(); ++i) if (doc.items[i].kind == eItemFunction && doc.items[i].info.opcode == tasg::opYawAbsolute) return (int)i;
	return -1;
}

static float YawValue(const IEditorModel& m) { return m.Document().items[YawItem(m)].info.value; }

static void bookmark_is_its_own_undo_step()
{
	CFakeModel model;
	SDriver d(&model, &g_atlas);
	d.Idle(3);
	const int yaw = YawItem(model);
	CHECK(yaw >= 0);
	if (yaw < 0) return;
	const float before = YawValue(model);
	std::string error;
	CHECK(model.Apply(MakeEdit(eEditSetValue, yaw, 0, 0, before + 0.1f), &error));       // the nudge
	const float nudged = YawValue(model);
	d.shell.View().camera = eCameraFree;
	d.Idle(1);
	d.Key("kF1", true);                                                                   // Ctrl+F1 saves bookmark 1
	CHECK(!EditorValue(model, "camera_1").empty());
	d.Key("kZ", true);                                                                    // one undo: the bookmark only
	CHECK(EditorValue(model, "camera_1").empty());
	CHECK(YawValue(model) == nudged);
	d.Key("kZ", true);                                                                    // the second: the nudge
	CHECK(YawValue(model) == before);
	d.Key("kY", true);                                                                    // redo: the nudge, then the bookmark
	CHECK(YawValue(model) == nudged && EditorValue(model, "camera_1").empty());
	d.Key("kY", true);
	CHECK(YawValue(model) == nudged && !EditorValue(model, "camera_1").empty());
	// Storing the value that is stored already changes no byte: no further step.
	const std::string text = WriteScript(model.Document());
	CHECK(model.ChangeQuietlyAsStep(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "camera_1=" + EditorValue(model, "camera_1")), &error));
	CHECK(WriteScript(model.Document()) == text);
	d.Key("kZ", true);
	CHECK(EditorValue(model, "camera_1").empty() && YawValue(model) == nudged);
}

static std::string NodeLabel(const IEditorModel& m, int node)
{
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	return node >= 0 && node < (int)nodes.size() ? nodes[node].label : std::string();
}

// No other kind of edit joins the step before it: after a nudge each of these is a step of its own.
static void other_edits_are_steps_of_their_own()
{
	CFakeModel model;
	const int yaw = YawItem(model);
	CHECK(yaw >= 0);
	if (yaw < 0) return;
	const float before = YawValue(model);
	std::string error;
	CHECK(model.Apply(MakeEdit(eEditSetValue, yaw, 0, 0, before + 0.1f), &error));
	const float nudged = YawValue(model);
	// a label
	CHECK(model.Apply(MakeEdit(eEditSetLabel, 1, 0, 0, 0.f, "first gate"), &error));
	CHECK(NodeLabel(model, 1) == "first gate");                                         // the label is in the document
	CHECK(model.Undo());
	CHECK(YawValue(model) == nudged && NodeLabel(model, 1) != "first gate");           // the undo took the label only
	CHECK(model.Undo());
	CHECK(YawValue(model) == before);
	// a convert (a gate to a timer)
	CHECK(model.Redo());
	CHECK(YawValue(model) == nudged);
	const std::string with_gate = WriteScript(model.Document());
	SEdit convert; std::string why;
	const int gate = [&]() { std::vector<SNode> nodes; BuildNodes(model.Document(), nodes); for (size_t k = 1; k < nodes.size(); ++k) if (nodes[k].wait_item >= 0 && model.Document().items[nodes[k].wait_item].info.opcode == tasg::opWaitZone) return (int)k; return -1; }();
	CHECK(gate > 0 && ConvertWaitEdit(model, gate, convert, why));
	if (gate > 0) CHECK(model.Apply(convert, &error));
	CHECK(WriteScript(model.Document()) != with_gate);
	CHECK(model.Undo());
	CHECK(WriteScript(model.Document()) == with_gate && YawValue(model) == nudged);
	// an import: its edits are one group, one step
	model.BeginEditGroup();
	CHECK(model.Apply(MakeEdit(eEditSetLabel, 1, 0, 0, 0.f, "imported"), &error));
	model.EndEditGroup();
	CHECK(model.Undo());
	CHECK(WriteScript(model.Document()) == with_gate && YawValue(model) == nudged);
	CHECK(model.Undo());
	CHECK(YawValue(model) == before);
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("bookmark_keys_in_the_table", bookmark_keys_in_the_table);
	run("ctrl_f_saves_f_recalls", ctrl_f_saves_f_recalls);
	run("bookmark_keeps_three_decimals", bookmark_keeps_three_decimals);
	run("bookmark_is_its_own_undo_step", bookmark_is_its_own_undo_step);
	run("other_edits_are_steps_of_their_own", other_edits_are_steps_of_their_own);
	return finish();
}
