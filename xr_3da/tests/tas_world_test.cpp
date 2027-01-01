// Standalone unit test of the TAS editor's world layer (not part of any vcxproj): the path helpers
// of core/TasEdGeometry.h, the trail's budget, picking, the gate handles, the world dial, the Alt
// gesture, placing palette elements, the ghost and the badges. The world is driven with synthetic
// input over the fake atlas of tas_test_util.h, the fake model and the flat world of
// tas_fake_model.h. Build:
//   build_test.bat tas_world_test      (writes intermediate\tas_tests_bin\tas_world_test.exe)
// The last line of a passing run is "all ok". The camera and ray tests of the brief are in
// tas_core_math_test.cpp.
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <algorithm>
#include <new>
#include "../TASScriptGrammar.h"
#include "core/TasEdGeometry.inl"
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
#include "ui/TasEdPalette.inl"
#include "core/TasEdProjectile.inl"
#include "ui/TasEdWorldDraw.inl"
#include "ui/TasEdWorldLayer.inl"
#include "ui/TasEdGizmo.inl"
#include "core/TasEdStats.inl"
#include "tas_fake_model.h"
#include "tas_test_util.h"

using namespace tased;
using namespace tased::ui;
using namespace tas_test;

// Every heap allocation of the program is counted (a steady frame of the world allocates next to nothing).
static size_t g_allocations = 0;
void* operator new(size_t n) { ++g_allocations; void* p = malloc(n ? n : 1); if (!p) throw std::bad_alloc(); return p; }
void* operator new[](size_t n) { ++g_allocations; void* p = malloc(n ? n : 1); if (!p) throw std::bad_alloc(); return p; }
void operator delete(void* p) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }

static SAtlas g_atlas;
static const float kW = 1920, kH = 1080;

// A path of the test's own making in place of the fake model's (the document stays the demo's).
class CSyntheticPath : public CFakeModel {
public:
	std::vector<SSample> samples;
	bool actor_at_playhead;
	unsigned changes;                                    // a new path of the test's making is a new path revision
	CSyntheticPath() : actor_at_playhead(true), changes(0), unvouched_from(UINT_MAX), changers(true) {}
	explicit CSyntheticPath(const std::string& script) : CFakeModel(script), actor_at_playhead(true), changes(0), unvouched_from(UINT_MAX), changers(true) {}
	bool changers;                                       // FALSE: no level changer
	virtual size_t LevelChangerCount() const { return changers ? CFakeModel::LevelChangerCount() : 0; }
	mutable size_t changer_reads = 0;                    // LevelChanger calls (each copies the changer's strings)
	virtual void LevelChanger(size_t index, SLevelChangerView& out) const { ++changer_reads; CFakeModel::LevelChanger(index, out); }
	void Line(size_t count, float yaw_deg, float step_m)
	{
		++changes;
		samples.clear();
		float dx, dz;
		DirectionFromYaw(yaw_deg, dx, dz);
		for (size_t i = 0; i < count; ++i)
		{
			SSample s;
			memset(&s, 0, sizeof(s));
			s.tick = i; s.steps = i; s.time_ms = (unsigned)(i * 10);
			s.pos[0] = dx * step_m * i; s.pos[2] = dz * step_m * i;
			s.vel[0] = dx * step_m * 100; s.vel[2] = dz * step_m * 100;
			samples.push_back(s);
		}
	}
	virtual size_t SampleCount() const { return samples.size(); }
	virtual const SSample& Sample(size_t tick) const { ++samples_read; return samples[tick]; }
	virtual size_t SimulatedTo() const { return samples.size(); }
	virtual bool ActorAtPlayhead() const { return actor_at_playhead; }
	virtual unsigned PathRevision() const { return CFakeModel::PathRevision() + changes * 100000u; }
	unsigned unvouched_from;                             // UINT_MAX: every tick vouched
	// A live run of the test's making: the first live_count samples of live; it differs from the
	// predicted path from differs_at on (UINT_MAX: the fake model's status).
	std::vector<SSample> live; size_t live_count = 0; unsigned differs_at = UINT_MAX;
	int live_changer = -1;                               // >= 0: the live run met a level changer on that tick and ended there
	bool not_verified = false;                           // TRUE: NOT VERIFIED, as after an edit
	virtual size_t LiveSampleCount() const { return live.empty() ? CFakeModel::LiveSampleCount() : live_count; }
	virtual const SSample& LiveSample(size_t tick) const { if (live.empty()) return CFakeModel::LiveSample(tick); ++samples_read; return live[tick]; }
	virtual void Status(SStatusView& out) const
	{
		CFakeModel::Status(out); out.unvouched_from = unvouched_from;
		if (differs_at != UINT_MAX) { out.verify = eVerifyDiffers; out.verify_tick = differs_at; }
		if (live_changer >= 0) out.live_changer_tick = live_changer;
		if (not_verified) out.verify = eVerifyNever;
	}
};

class CElsewhereModel : public CFakeModel {
public:
	virtual bool ActorAtPlayhead() const { return false; }
};

static SVec V(float x, float y, float z) { SVec v = { x, y, z }; return v; }
static SVec PosOf(const SSample& s) { return V(s.pos[0], s.pos[1], s.pos[2]); }

static SWorldFrame MakeFrame(const SVec& eye, const SVec& target)
{
	SWorldFrame fr;
	const SVec dir = Sub(target, eye);
	fr.view = LookTo(eye, dir, V(0, 1, 0));
	fr.proj = Perspective(VerticalFovDeg(90, kW / kH), kW / kH, 0.1f, 2000);
	fr.eye = eye;
	fr.right = V(fr.view.m[0], fr.view.m[4], fr.view.m[8]);
	fr.up = V(fr.view.m[1], fr.view.m[5], fr.view.m[9]);
	fr.screen_w = kW; fr.screen_h = kH;
	fr.world_rect = MakeRect(0, 0, kW, kH);
	return fr;
}

// A model, a view state, the rows and the world, one frame at a time.
struct SRig {
	CFakeModel* model; SViewState view; std::vector<SNodeView> nodes; CContext ctx; CFakeWorld world; SDragPayload drag;
	CWorldDrawList list; SWorldFrame frame; SWorldResult result; double time;
	bool palette;
	size_t world_allocations = 0;                        // heap allocations of the last BuildWorld
	bool popup = false; SRect popup_rect;               // an open popup over the world (as the main menu blocks it)
	explicit SRig(CFakeModel* m) : model(m), time(1), palette(false)
	{
		ResetPanelState(); ResetWorldState();
		DefaultViewState(view);
		memset(&drag, 0, sizeof(drag));
		drag.element_id = -1;
		frame = MakeFrame(V(-10, 50, -18), V(-10, 0, 30));
		BuildNodeViews(*model, nodes);
	}
	void Frame(SInput in)
	{
		model->FrameTick();                              // the session's frame begins: a cut_after_edit model cuts its path here
		in.time = time; time += 0.05;
		ctx.BeginFrame(in, &g_atlas);
		BuildNodeViews(*model, nodes);
		SFrameContext f = { &ctx, model, &view, &nodes };
		list.Clear();
		const size_t allocations_before = g_allocations;
		BuildWorld(f, frame, world, drag, list, result);
		world_allocations = g_allocations - allocations_before;
		if (palette) { int dc = -1; PalettePanel(f, MakeRect(12, 850, 1896, 108), drag, dc); }   // the real palette after the world, as the shell orders them
		if (popup) ctx.BlockOverlay(popup_rect);
		ctx.EndFrame();
	}
	void Idle(float x = 5, float y = 5) { Frame(MakeInput(x, y, 0)); }
	// Press at (x0, y0), move to (x1, y1) in steps, release there.
	void DragTo(float x0, float y0, float x1, float y1, bool alt = false, bool shift = false, bool ctrl = false)
	{
		const int steps = 6;
		for (int k = 0; k <= steps + 1; ++k)
		{
			const float t = k == 0 ? 0.f : k > steps ? 1.f : (float)k / steps;
			SInput in = MakeInput(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, 0);
			in.alt = alt; in.shift = shift; in.ctrl = ctrl;
			if (k == 0) Press(in); else if (k <= steps) Hold(in); else Release(in);
			Frame(in);
		}
	}
	void Click(float x, float y, bool shift = false)
	{
		SInput in = MakeInput(x, y, 0); in.shift = shift; Press(in); Frame(in);
		in = MakeInput(x, y, 0); in.shift = shift; Release(in); Frame(in);
	}
	bool ToScreen(const SVec& p, float& x, float& y) const
	{
		float depth;
		return Project(Mul(frame.view, frame.proj), p, kW, kH, x, y, depth);
	}
	SVec GroundUnder(float x, float y) const
	{
		SVec o, d; ScreenRay(frame.view, frame.proj, kW, kH, x, y, o, d);
		const float t = -o.y / d.y;
		return Add(o, Scale(d, t));
	}
	int RowOfNode(int node) const { for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i].node == node) return (int)i; return -1; }
};

static int NodeCount(const SDocument& doc) { std::vector<SNode> n; BuildNodes(doc, n); return (int)n.size(); }

// The rows of the demo that hold a gate (not the start), in order.
static std::vector<int> GateNodes(const SDocument& doc)
{
	std::vector<SNode> n; BuildNodes(doc, n);
	std::vector<int> out;
	for (size_t k = 1; k < n.size(); ++k)
		if (n[k].wait_item >= 0 && doc.items[n[k].wait_item].info.opcode == tasg::opWaitZone) out.push_back((int)k);
	return out;
}

static const tasg::SZone& ZoneOfNode(const SDocument& doc, int node)
{
	std::vector<SNode> n; BuildNodes(doc, n);
	return doc.items[n[node].wait_item].info.zone;
}

static int YawItemOf(const IEditorModel& m, const SNodeView& row, float* out_value)
{
	std::vector<int> items; ViewItems(m, row, items);
	int found = -1;
	for (size_t i = 0; i < items.size(); ++i)
	{
		const SItem& it = m.Document().items[items[i]];
		if (it.kind == eItemFunction && it.info.opcode == tasg::opYawAbsolute) { found = items[i]; if (out_value) *out_value = it.info.value; }
	}
	return found;
}

// ---------------------------------------------------------------------------------------------
// Path helpers
// ---------------------------------------------------------------------------------------------
static void closest_sample_picks_within_pixels()
{
	CFakeModel m;
	const SWorldFrame fr = MakeFrame(V(-10, 50, -18), V(-10, 0, 30));
	const SMat4 vp = Mul(fr.view, fr.proj);
	float x0, y0, x1, y1, d;
	CHECK(Project(vp, PosOf(m.Sample(299)), kW, kH, x0, y0, d));
	CHECK(Project(vp, PosOf(m.Sample(301)), kW, kH, x1, y1, d));
	float nx = -(y1 - y0), ny = x1 - x0;                        // across the path on the screen
	const float len = sqrtf(nx * nx + ny * ny); nx /= len; ny /= len;
	float x, y;
	CHECK(Project(vp, PosOf(m.Sample(300)), kW, kH, x, y, d));
	SVec o, dir;
	ScreenRay(fr.view, fr.proj, kW, kH, x + nx * 3, y + ny * 3, o, dir);
	const int hit = ClosestSample(m, o, dir, 8, vp, kW, kH);
	CHECK(hit >= 299 && hit <= 301);
	ScreenRay(fr.view, fr.proj, kW, kH, x + nx * 30, y + ny * 30, o, dir);
	CHECK(ClosestSample(m, o, dir, 8, vp, kW, kH) == -1);
	CSyntheticPath empty;
	CHECK(ClosestSample(empty, o, dir, 1000, vp, kW, kH) == -1);
}

static void tangent_yaw_of_straight_path()
{
	CSyntheticPath m;
	m.Line(200, 30, 0.05f);
	float yaw = 0;
	PathTangentYaw(m, 50, yaw); CHECK(close_to(yaw, 30, 0.01f));
	PathTangentYaw(m, 0, yaw); CHECK(close_to(yaw, 30, 0.01f));
	PathTangentYaw(m, 199, yaw); CHECK(close_to(yaw, 30, 0.01f));
	m.Line(200, -120, 0.05f);
	PathTangentYaw(m, 500, yaw); CHECK(close_to(yaw, -120, 0.01f));   // beyond the end: the last tick
	CSyntheticPath empty;
	yaw = 7; PathTangentYaw(empty, 3, yaw); CHECK(yaw == 0);
	tasg::SZone z;
	CHECK(tasg::ParseZoneText("zone(1, 2, 3 | 2, 3, 0.2, 90, 0)", z));
	const SBox b = BoxFromZone(z);
	CHECK(close_to(b.center.x, 1) && close_to(b.center.y, 2) && close_to(b.center.z, 3));
	CHECK(close_to(Length(b.half_axis[0]), 2) && close_to(Length(b.half_axis[1]), 3) && close_to(Length(b.half_axis[2]), 0.2f));
	CHECK(close_to(b.half_axis[0].z, 2));                                // yaw 90: the length along +z
}

// ---------------------------------------------------------------------------------------------
// The trail
// ---------------------------------------------------------------------------------------------
static void trail_budget_and_empty_path()
{
	{
		CSyntheticPath m;
		SRig rig(&m);
		rig.Idle();
		CHECK(WorldState().trail_vertices == 0);
		CHECK(WorldState().trail_xy.empty());
	}
	CSyntheticPath m;
	m.Line(180000, 90, 0.001f);                                          // 180 m along +x
	SRig rig(&m);
	rig.frame = MakeFrame(V(90, 120, 0.01f), V(90, 0, 0));
	rig.Idle();
	const SWorldState& s = WorldState();
	CHECK(s.trail_vertices > 0);
	CHECK(s.trail_vertices <= (size_t)kWorldTrailBudget);
	CHECK(s.trail_xy.size() > 100);
	bool spaced = true;
	for (size_t r = 0; r < s.trail_runs.size(); ++r)
	{
		const size_t from = (size_t)s.trail_runs[r], to = r + 1 < s.trail_runs.size() ? (size_t)s.trail_runs[r + 1] : s.trail_xy.size() / 2;
		for (size_t i = from + 1; i < to; ++i)
		{
			const float dx = s.trail_xy[i * 2] - s.trail_xy[i * 2 - 2], dy = s.trail_xy[i * 2 + 1] - s.trail_xy[i * 2 - 1];
			if (sqrtf(dx * dx + dy * dy) < kWorldMinStepPx) spaced = false;
		}
	}
	CHECK(spaced);
	// Seen from the side and close, most of the line is outside the view: culled.
	rig.frame = MakeFrame(V(90, 1.5f, -3), V(90, 0, 0));
	rig.Idle();
	CHECK(WorldState().trail_vertices > 0 && WorldState().trail_vertices <= (size_t)kWorldTrailBudget);
}

// ---------------------------------------------------------------------------------------------
// Gates
// ---------------------------------------------------------------------------------------------
static void gate_move_ground_snap()
{
	CFakeModel m;
	SRig rig(&m);
	const int gate = GateNodes(m.Document())[0];
	rig.view.selected_nodes.push_back(gate);
	rig.view.snap = eSnapGround;
	rig.Idle();
	const SWorldHandles& h = WorldState().handles;
	CHECK(h.gate);
	if (!h.gate) return;
	const std::string before = WriteScript(m.Document());
	const float tx = h.move[0] + 140, ty = h.move[1] + 60;
	rig.DragTo(h.move[0], h.move[1], tx, ty);
	const SVec ground = rig.GroundUnder(tx, ty);
	const tasg::SZone& z = ZoneOfNode(m.Document(), gate);
	CHECK(close_to(z.center.x, ground.x, 0.02f) && close_to(z.center.z, ground.z, 0.02f));
	CHECK(close_to(z.center.y - z.extents.y, 0, 0.02f));                    // the foot on the ground
	CHECK(!m.Interactive());
	CHECK(m.Undo());
	CHECK(WriteScript(m.Document()) == before);                             // one group
	CHECK(!m.CanUndo());
}

// A drag snaps only what it moves (fix round 1 of Task 16): a horizontal move without snapping writes x and z
// with three decimals and leaves the hand-written height, extents and yaw of the gate as they are.
static void gizmo_snaps_only_what_it_moves()
{
	CFakeModel m;
	const int gate = GateNodes(m.Document())[0];
	std::vector<SNode> n; BuildNodes(m.Document(), n);
	tasg::SZone z = ZoneOfNode(m.Document(), gate);
	z.center.y = 1.0125f; z.extents.x = 0.3125f; z.yaw_deg = 44.25f;
	tasg::FinalizeZone(z);
	SEdit e = MakeEdit(eEditSetZone, n[gate].wait_item);
	e.zone = z;
	CHECK(m.Apply(e));
	SRig rig(&m);
	rig.view.selected_nodes.push_back(gate);
	rig.view.snap_on = false;
	rig.Idle();
	const SWorldHandles& h = WorldState().handles;
	CHECK(h.gate);
	if (!h.gate) return;
	rig.DragTo(h.move[0], h.move[1], h.move[0] + 90, h.move[1] + 30);
	const tasg::SZone& after = ZoneOfNode(m.Document(), gate);
	CHECK(after.center.x != z.center.x || after.center.z != z.center.z);         // it moved
	CHECK(after.center.y == 1.0125f && after.extents.x == 0.3125f && after.extents.y == z.extents.y && after.extents.z == z.extents.z && after.yaw_deg == 44.25f);
	CHECK(after.center.x == SnapToStep(after.center.x, 3) && after.center.z == SnapToStep(after.center.z, 3));
}

// A handle drag projects the pointer with the camera of its press (Task 18 of plan 2): the follow
// camera moves with every re-simulation of the drag's own change, and a pointer held still must not
// change the value again. Here the camera moves between the frames of a held pointer: the gate's height
// stays the one of the pointer's move, and the drag is one step.
static void handle_drag_keeps_the_camera_of_its_press()
{
	CFakeModel m;
	SRig rig(&m);
	const int gate = GateNodes(m.Document())[0];
	rig.view.selected_nodes.push_back(gate);
	rig.view.snap_on = false;
	rig.Idle();
	const SWorldHandles& h = WorldState().handles;
	CHECK(h.gate);
	if (!h.gate) return;
	const float x = h.lift[0], y = h.lift[1];
	const float y0 = ZoneOfNode(m.Document(), gate).center.y;
	SInput in = MakeInput(x, y, 0); Press(in); rig.Frame(in);
	in = MakeInput(x, y - 30, 0); Hold(in); rig.Frame(in);
	const float moved = ZoneOfNode(m.Document(), gate).center.y;
	CHECK(moved > y0);
	const unsigned revision = m.DocumentRevision();
	for (int k = 1; k <= 4; ++k)
	{
		rig.frame = MakeFrame(V(-10, 50 + 3.f * k, -18 - 2.f * k), V(-10, 0, 30));     // the camera moves, the pointer does not
		in = MakeInput(x, y - 30, 0); Hold(in); rig.Frame(in);
	}
	CHECK(ZoneOfNode(m.Document(), gate).center.y == moved);
	CHECK(m.DocumentRevision() == revision);                               // no further change
	in = MakeInput(x, y - 30, 0); Release(in); rig.Frame(in);
	CHECK(ZoneOfNode(m.Document(), gate).center.y == moved);
	CHECK(m.Undo());
	CHECK(ZoneOfNode(m.Document(), gate).center.y == y0);                  // one step
}

static void gate_move_path_snap_turns_across_path()
{
	CFakeModel m;
	SRig rig(&m);
	const int gate = GateNodes(m.Document())[0];
	rig.view.selected_nodes.push_back(gate);
	rig.view.snap = eSnapPath;
	rig.Idle();
	const SWorldHandles& h = WorldState().handles;
	CHECK(h.gate);
	if (!h.gate) return;
	const SVec target = PosOf(m.Sample(60));
	float yaw60; PathTangentYaw(m, 60, yaw60);
	float tx, ty;
	CHECK(rig.ToScreen(target, tx, ty));
	rig.DragTo(h.move[0], h.move[1], tx + 2, ty + 1);
	const tasg::SZone& z = ZoneOfNode(m.Document(), gate);
	CHECK(fabsf(z.center.x - target.x) < 0.2f && fabsf(z.center.z - target.z) < 0.2f);
	CHECK(close_to(z.center.y - z.extents.y, target.y, 0.02f));
	CHECK(fabsf(WrapDegrees(z.yaw_deg + yaw60)) < 1.f);                     // across the path: the zone's yaw is minus the path's
	CHECK(m.Undo() && !m.CanUndo());
}


// A gate moved along a diagonal path: its yaw is derived from the path, in tenths of a degree (the
// path's float noise sits in the third decimal).
static void gate_move_path_snap_yaw_in_tenths()
{
	std::string text = FakeDemoScript();
	const size_t at = text.find("yaw(-44)");
	CHECK(at != std::string::npos);
	if (at == std::string::npos) return;
	text.replace(at, 8, "yaw(-33.37)");   // a diagonal that is no tenth of a degree
	CFakeModel m(text);
	float raw; PathTangentYaw(m, 60, raw);
	CHECK(fabsf(raw * 10 - floorf(raw * 10 + 0.5f)) > 1e-3f);   // the path itself is not on a tenth
	SRig rig(&m);
	const int gate = GateNodes(m.Document())[0];
	rig.view.selected_nodes.push_back(gate);
	rig.view.snap = eSnapPath;
	rig.Idle();
	const SWorldHandles& h = WorldState().handles;
	CHECK(h.gate);
	if (!h.gate) return;
	float tx, ty;
	CHECK(rig.ToScreen(PosOf(m.Sample(60)), tx, ty));
	rig.DragTo(h.move[0], h.move[1], tx + 2, ty + 1);
	const float yaw = ZoneOfNode(m.Document(), gate).yaw_deg;
	CHECK(fabsf(yaw) > 1.f && fabsf(yaw * 10 - floorf(yaw * 10 + 0.5f)) < 1e-3f);
	CHECK(m.Undo() && !m.CanUndo());
}

// ---------------------------------------------------------------------------------------------
// Yaw
// ---------------------------------------------------------------------------------------------
static int YawGateRow(SRig& rig)
{
	for (size_t i = 0; i < rig.nodes.size(); ++i)
		if (!rig.nodes[i].is_jump && rig.nodes[i].node > 0 && YawItemOf(*rig.model, rig.nodes[i], 0) >= 0) return (int)i;
	return -1;
}

static void world_dial_drag_changes_yaw()
{
	CFakeModel m;
	SRig rig(&m);
	const int row = YawGateRow(rig);
	CHECK(row >= 0);
	if (row < 0) return;
	float yaw = 0;
	YawItemOf(m, rig.nodes[row], &yaw);
	CHECK(close_to(yaw, -35));
	rig.view.selected_nodes.push_back(rig.nodes[row].node);
	rig.Idle();
	const SWorldHandles& h = WorldState().handles;
	CHECK(h.dial);
	if (!h.dial) return;
	const SSample& s = m.Sample((size_t)rig.nodes[row].tick);
	float dx, dz; DirectionFromYaw(25, dx, dz);
	float tx, ty;
	CHECK(rig.ToScreen(V(s.pos[0] + dx * kWorldDialM, s.pos[1], s.pos[2] + dz * kWorldDialM), tx, ty));
	rig.DragTo(h.dial_knob[0], h.dial_knob[1], tx, ty);
	BuildNodeViews(m, rig.nodes);
	YawItemOf(m, rig.nodes[row], &yaw);
	CHECK(fabsf(yaw - 25) < 0.3f);
	CHECK(m.Undo() && !m.CanUndo());
	YawItemOf(m, rig.nodes[row], &yaw);
	CHECK(close_to(yaw, -35));
}

// G2-I1 (Task 20 of plan 2): the session applies a drag's text at the start of the next frame and cuts
// the path at the changed tick until that frame's ticks have run (the fake's cut_after_edit). A drag in
// the world reads the path it began on: the move handle with the path snap and the world dial make one
// edit per pointer position and none while the pointer rests, and the dragged thing stays where the
// pointer put it. Meanwhile a gate the cut run has not reached is drawn waiting, not missed.
static void a_drag_in_the_world_reads_the_path_it_began_on()
{
	{
		CFakeModel m;
		m.cut_after_edit = true;
		SRig rig(&m);
		const int gate = GateNodes(m.Document())[0];
		rig.view.selected_nodes.push_back(gate);
		rig.view.snap = eSnapPath; rig.view.snap_on = true;
		rig.Idle();
		const SWorldHandles& h = WorldState().handles;
		CHECK(h.gate);
		if (!h.gate) return;
		std::vector<SSample> at_press;                                         // the path the drag begins on
		for (size_t i = 0; i < m.SampleCount(); ++i) at_press.push_back(m.Sample(i));
		SInput in = MakeInput(h.move[0], h.move[1], 0); Press(in); rig.Frame(in);
		const size_t before = m.applied.size();
		const int ticks[4] = { 40, 52, 64, 76 };
		float x = 0, y = 0;
		size_t per_position = 0;
		for (int k = 0; k < 4; ++k)
		{
			CHECK(rig.ToScreen(PosOf(at_press[ticks[k]]), x, y));
			const size_t was = m.applied.size();
			in = MakeInput(x + 1, y, 0); Hold(in); rig.Frame(in);
			if (m.applied.size() == was + 1) ++per_position;
		}
		CHECK(per_position == 4);                                              // one edit for each pointer position
		const size_t moved = m.applied.size();
		bool waiting_drawn = false, missed_drawn = false;
		for (int k = 0; k < 6; ++k)
		{
			in = MakeInput(x + 1, y, 0); Hold(in); rig.Frame(in);
			SStatusView st; m.Status(st);
			if (st.status == eStatusSimulating)
			{
				waiting_drawn = waiting_drawn || rig.list.CountColor(false, WithAlpha(kAccent, kWorldGateWaitAlpha)) > 0;
				missed_drawn = missed_drawn || rig.list.CountColor(false, kError) > 0;
			}
		}
		CHECK(m.applied.size() == moved);                                      // none while the pointer rests
		CHECK(m.applied.size() - before == 4);
		const tasg::SZone& z = ZoneOfNode(m.Document(), gate);
		const SVec target = PosOf(at_press[76]);
		CHECK(fabsf(z.center.x - target.x) < 0.2f && fabsf(z.center.z - target.z) < 0.2f);
		CHECK(waiting_drawn && !missed_drawn);                                 // the cut run has not got there: waiting, not missed
		in = MakeInput(x + 1, y, 0); Release(in); rig.Frame(in);
		CHECK(m.Undo() && !m.CanUndo());
	}
	{
		CFakeModel m;
		m.cut_after_edit = true;
		SRig rig(&m);
		const int row = YawGateRow(rig);
		CHECK(row >= 0);
		if (row < 0) return;
		rig.view.selected_nodes.push_back(rig.nodes[row].node);
		rig.Idle();
		const SWorldHandles& h = WorldState().handles;
		CHECK(h.dial);
		if (!h.dial) return;
		const SVec c = PosOf(m.Sample((size_t)rig.nodes[row].tick));
		SInput in = MakeInput(h.dial_knob[0], h.dial_knob[1], 0); Press(in); rig.Frame(in);
		const float yaws[5] = { -20, -5, 10, 25, 40 };
		size_t per_position = 0;
		bool dial_drawn = true;
		float x = 0, y = 0;
		for (int k = 0; k < 5; ++k)
		{
			float dx, dz; DirectionFromYaw(yaws[k], dx, dz);
			CHECK(rig.ToScreen(V(c.x + dx * kWorldDialM, c.y, c.z + dz * kWorldDialM), x, y));
			const size_t was = m.applied.size();
			in = MakeInput(x, y, 0); Hold(in); rig.Frame(in);
			if (m.applied.size() == was + 1) ++per_position;
			dial_drawn = dial_drawn && WorldState().handles.dial;               // the dial stays drawn in every frame of the drag
		}
		CHECK(per_position == 5);
		CHECK(dial_drawn);
		const size_t moved = m.applied.size();
		for (int k = 0; k < 4; ++k) { in = MakeInput(x, y, 0); Hold(in); rig.Frame(in); }
		CHECK(m.applied.size() == moved);
		in = MakeInput(x, y, 0); Release(in); rig.Frame(in);
		BuildNodeViews(m, rig.nodes);
		float yaw = 0;
		YawItemOf(m, rig.nodes[row], &yaw);
		CHECK(fabsf(yaw - 40) < 0.3f);
		CHECK(m.Undo() && !m.CanUndo());
	}
}

// G2-M5 (Task 20 of plan 2): a face handle follows the pointer's move, not its place: pressed a few
// pixels beside the handle and moved like a press on it, the gate's length changes alike. G2-M3: an
// unsnapped move whose ray meets the gate's plane farther than kWorldRayProbeM changes nothing.
static void face_handles_keep_the_offset_of_the_press()
{
	float lengths[2] = { 0, 0 };
	for (int k = 0; k < 2; ++k)
	{
		CFakeModel m;
		SRig rig(&m);
		const int gate = GateNodes(m.Document())[0];
		rig.view.selected_nodes.push_back(gate);
		rig.view.snap_on = false;
		rig.Idle();
		const SWorldHandles& h = WorldState().handles;
		CHECK(h.gate);
		if (!h.gate) return;
		const float dx = h.face[0][0] - h.face[1][0], dy = h.face[0][1] - h.face[1][1], l = sqrtf(dx * dx + dy * dy);
		const float ux = l > 0 ? dx / l : 1, uy = l > 0 ? dy / l : 0;          // the face's outward direction on the screen
		const float off = k == 0 ? 0.f : 6.f;
		const float x0 = h.face[0][0] + ux * off, y0 = h.face[0][1] + uy * off;
		rig.DragTo(x0, y0, x0 + ux * 30, y0 + uy * 30);
		lengths[k] = ZoneOfNode(m.Document(), gate).extents.x;
	}
	CHECK(fabsf(lengths[0] - lengths[1]) < 0.01f);
	// The pointer just below the horizon: the plane is met hundreds of metres away, nothing moves.
	CFakeModel m;
	SRig rig(&m);
	const int gate = GateNodes(m.Document())[0];
	rig.view.selected_nodes.push_back(gate);
	rig.view.snap_on = false;
	rig.frame = MakeFrame(V(-10, 1.5f, -18), V(-10, 1.49f, 30));           // looking along the ground
	rig.Idle();
	const SWorldHandles& h = WorldState().handles;
	if (!h.gate) return;
	const tasg::SZone before = ZoneOfNode(m.Document(), gate);
	SInput in = MakeInput(h.move[0], h.move[1], 0); Press(in); rig.Frame(in);
	in = MakeInput(h.move[0], kH * 0.5f + 0.2f, 0); Hold(in); rig.Frame(in);  // a ray a hair below the horizon
	in = MakeInput(h.move[0], kH * 0.5f + 0.2f, 0); Release(in); rig.Frame(in);
	const tasg::SZone& after = ZoneOfNode(m.Document(), gate);
	CHECK(fabsf(after.center.x - before.center.x) < kWorldRayProbeM && fabsf(after.center.z - before.center.z) < kWorldRayProbeM);
}

static void alt_drag_turns_yaw()
{
	CFakeModel m;
	SRig rig(&m);
	const int row = YawGateRow(rig);
	CHECK(row >= 0);
	if (row < 0) return;
	rig.view.selected_nodes.push_back(rig.nodes[row].node);
	rig.Idle();
	rig.DragTo(300, 900, 400, 930, true);                                   // 100 px to the right
	float yaw = 0;
	BuildNodeViews(m, rig.nodes);
	YawItemOf(m, rig.nodes[row], &yaw);
	CHECK(close_to(yaw, -25, 0.05f));
	CHECK(rig.view.selected_nodes.size() == 1);                              // the drag selected nothing else
	CHECK(m.Undo() && !m.CanUndo());
	// Left Ctrl: ten times finer.
	rig.DragTo(300, 900, 400, 900, true, false, true);
	BuildNodeViews(m, rig.nodes);
	YawItemOf(m, rig.nodes[row], &yaw);
	CHECK(close_to(yaw, -34, 0.05f));
}

// The values of the document's yaw() items, in order.
static std::vector<float> YawValues(const SDocument& doc)
{
	std::vector<float> out;
	for (size_t i = 0; i < doc.items.size(); ++i)
		if (doc.items[i].kind == eItemFunction && doc.items[i].info.opcode == tasg::opYawAbsolute) out.push_back(doc.items[i].info.value);
	return out;
}

// Play test F1 of 2026-11-20: an Alt drag on the plain row of a node that a jump takes off from. A
// yaw() added to that node joins the jump's take-off run, so the row's own chips never hold it. The
// drag sets the node's last yaw (the one in force on the row's tick, the inspector's RowYawItem) and
// adds one only when the node has none; the bubble shows the dragged value; one undo step takes the
// drag back. Case 0 is the play test's `waitPH(150); yaw(-40)` before a jump, case 1 a node with no yaw.
static void alt_drag_on_the_row_before_a_jump_sets_one_yaw()
{
	const std::string head =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = t\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\n";
	const std::string tail = "+jump; airborne(); -jump; ground(); waitPH(6)\r\nwaitPH(20)\r\n";
	for (int c = 0; c < 2; ++c)
	{
		const std::string text = head + (c == 0 ? "waitPH(10); yaw(-40)\r\n" : "waitPH(10)\r\n") + tail;
		CFakeModel m(text);
		CHECK(!m.Document().read_only);
		SRig rig(&m);
		int row = -1;
		for (size_t i = 0; i < rig.nodes.size(); ++i) if (!rig.nodes[i].is_jump && rig.nodes[i].node == 1) row = (int)i;
		CHECK(row >= 0 && row + 1 < (int)rig.nodes.size());
		if (row < 0 || row + 1 >= (int)rig.nodes.size()) return;
		CHECK(rig.nodes[row + 1].is_jump && rig.nodes[row + 1].takeoff_node == 1);
		CHECK(YawItemOf(m, rig.nodes[row], 0) == -1);                          // the row's own chips hold no yaw
		float yaw = 0;
		CHECK((YawItemOf(m, rig.nodes[row + 1], &yaw) >= 0) == (c == 0) && (c != 0 || close_to(yaw, -40)));   // the jump's "At take-off" chip
		const std::vector<float> before = YawValues(m.Document());
		rig.view.selected_nodes.push_back(1);
		rig.Idle();
		SInput in = MakeInput(300, 900, 0); in.alt = true; Press(in); rig.Frame(in);
		for (int k = 1; k <= 4; ++k) { in = MakeInput(300 + 20.f * k, 900, 0); in.alt = true; Hold(in); rig.Frame(in); }
		SDrawLog log; rig.ctx.Overlay().SetLog(&log);
		in = MakeInput(400, 900, 0); in.alt = true; Hold(in); rig.Frame(in);  // 100 px to the right
		rig.ctx.Overlay().SetLog(0);
		in = MakeInput(400, 900, 0); in.alt = true; Release(in); rig.Frame(in);
		const std::vector<float> after = YawValues(m.Document());
		CHECK(after.size() == before.size() + (c == 0 ? 0 : 1));               // one yaw set, or one added and then set
		if (after.size() != before.size() + (c == 0 ? 0 : 1)) continue;
		CHECK(close_to(after[0], -44));                                        // the start row's yaw is not touched
		if (c == 0) CHECK(close_to(after[1], -30, 0.05f));                     // -40 and 100 px at kDialAltDegPerPx
		BuildNodeViews(m, rig.nodes);
		CHECK(YawItemOf(m, rig.nodes[row + 1], &yaw) >= 0 && yaw == after[1]); // the take-off yaw, as the jump row shows it
		char want[32];
		snprintf(want, sizeof(want), "yaw %.3f \xB7 ", after[1]);
		CHECK(FindTextContaining(log, want) != 0);                             // the bubble: the dragged value
		CHECK(m.Undo() && !m.CanUndo());                                       // one undo step
		CHECK(WriteScript(m.Document()) == text);
	}
}

// ---------------------------------------------------------------------------------------------
// Selecting
// ---------------------------------------------------------------------------------------------
static void click_selects_node_by_disc()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	const SWorldState& s = WorldState();
	CHECK(!s.disc_nodes.empty());
	// A row alone on its tick: the first gate.
	const int gate = GateNodes(m.Document())[0];
	int at = -1;
	for (size_t i = 0; i < s.disc_nodes.size(); ++i) if (s.disc_nodes[i] == gate) at = (int)i;
	CHECK(at >= 0);
	if (at < 0) return;
	const float x = s.disc_xy[at * 2], y = s.disc_xy[at * 2 + 1];
	rig.Click(x + 4, y - 3);
	CHECK(rig.view.selected_nodes.size() == 1 && rig.view.selected_nodes[0] == gate);
	CHECK(rig.result.clicked_node == gate);                                  // reported in the frame of the release
	rig.Idle();
	CHECK(rig.result.clicked_node == -1);
	// Selected, the gate's foot handle lies under its disc: a click without moving still selects.
	rig.view.selected_nodes.clear();
	rig.view.selected_nodes.push_back(0);
	rig.Idle();
	rig.Click(x, y);
	CHECK(rig.view.selected_nodes.size() == 1 && rig.view.selected_nodes[0] == gate);
	// Shift adds the start row; a click on nothing clears.
	const float sx = s.disc_xy[0], sy = s.disc_xy[1];
	const int first = s.disc_nodes[0];
	rig.Click(sx, sy, true);
	CHECK(rig.view.selected_nodes.size() == 2 && rig.view.selected_nodes[1] == first);
	rig.Click(1800, 60);
	CHECK(rig.view.selected_nodes.empty());
	CHECK(rig.result.clicked_empty);
}

// ---------------------------------------------------------------------------------------------
// Placing elements
// ---------------------------------------------------------------------------------------------
static void drop_element_inserts_gate_node()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	const int before = NodeCount(m.Document());
	const SVec p = PosOf(m.Sample(300));
	float x, y;
	CHECK(rig.ToScreen(p, x, y));
	rig.drag.active = true; rig.drag.element_id = eElGate; rig.drag.start_x = 100; rig.drag.start_y = 1000;
	SInput in = MakeInput(x, y, 0); Hold(in); rig.Frame(in);
	CHECK(NodeCount(m.Document()) == before);                                // nothing before the release
	in = MakeInput(x, y, 0); Release(in); rig.Frame(in);
	rig.drag.active = false;
	CHECK(NodeCount(m.Document()) == before + 1);
	CHECK(rig.view.selected_nodes.size() == 1);
	if (rig.view.selected_nodes.size() != 1) return;
	const int node = rig.view.selected_nodes[0];
	const tasg::SZone& z = ZoneOfNode(m.Document(), node);
	CHECK(fabsf(z.center.x - p.x) < 0.2f && fabsf(z.center.z - p.z) < 0.2f);
	BuildNodeViews(m, rig.nodes);
	const int row = rig.RowOfNode(node);
	CHECK(row >= 0 && abs(rig.nodes[row].tick - 300) <= 4);
	CHECK(rig.nodes[row].reached);
	// A jump element dropped into the world: a gate node and the jump on it, the jump selected.
	const int jumps_before = (int)std::count_if(rig.nodes.begin(), rig.nodes.end(), [](const SNodeView& v) { return v.is_jump; });
	CHECK(rig.ToScreen(PosOf(m.Sample(250)), x, y));
	rig.drag.active = true; rig.drag.element_id = eElJump;
	in = MakeInput(x, y, 0); Release(in); rig.Frame(in);
	rig.drag.active = false;
	BuildNodeViews(m, rig.nodes);
	const int jumps_after = (int)std::count_if(rig.nodes.begin(), rig.nodes.end(), [](const SNodeView& v) { return v.is_jump; });
	CHECK(jumps_after == jumps_before + 1);
	CHECK(rig.view.selected_nodes.size() == 1 && rig.RowOfNode(rig.view.selected_nodes[0]) >= 0 && rig.nodes[rig.RowOfNode(rig.view.selected_nodes[0])].is_jump);
}

// Task 30: a drop snaps only onto a path that moves. A trail of standing samples takes no drop (the
// level point under the pointer, as with snapping off); a trail that stands and then moves takes the
// drop at the nearest sample on which the actor moves.
static bool SampleMoves30(const CFakeModel& m, size_t t)
{
	const SVec p = PosOf(m.Sample(t));
	if (t > 0) { const SVec q = PosOf(m.Sample(t - 1)); if (Length(Sub(p, q)) >= kWorldSnapMoveM) return true; }
	if (t + 1 < m.SampleCount()) { const SVec q = PosOf(m.Sample(t + 1)); if (Length(Sub(p, q)) >= kWorldSnapMoveM) return true; }
	return false;
}

// Drops a gate with the pointer at (x, y) and returns the planned place (snapping on or off).
static tased::world_detail::SPlace DropPlan30(SRig& rig, bool snap, float x, float y)
{
	rig.view.snap_on = snap; rig.view.snap = eSnapPath;
	rig.drag.active = true; rig.drag.element_id = eElGate; rig.drag.start_x = 100; rig.drag.start_y = 1000;
	SInput in = MakeInput(x, y, 0); Hold(in); rig.Frame(in);
	rig.drag.active = false;
	return tased::world_detail::PreviewCache().place;
}

// The pointer does not snap: the planned place is the one of the level point (that of snapping off).
static bool NoSnap30(SRig& rig, float x, float y)
{
	const tased::world_detail::SPlace on = DropPlan30(rig, true, x, y), off = DropPlan30(rig, false, x, y);
	return on.valid && off.valid && on.trail_tick < 0 && off.trail_tick < 0 && on.edits.size() == off.edits.size()
		&& fabsf(on.zone.center.x - off.zone.center.x) < 0.001f && fabsf(on.zone.center.y - off.zone.center.y) < 0.001f && fabsf(on.zone.center.z - off.zone.center.z) < 0.001f;
}

// The moving sample nearest to (bx, by) on the screen, -1 none.
static int NearestMoving30(const CFakeModel& m, SRig& rig, float bx, float by, float* dist)
{
	int want = -1; float want_d = 1e9f;
	for (size_t t = 0; t < m.SampleCount(); ++t)
	{
		float x, y;
		if (!SampleMoves30(m, t) || !rig.ToScreen(PosOf(m.Sample(t)), x, y)) continue;
		const float d = sqrtf((x - bx) * (x - bx) + (y - by) * (y - by));
		if (d < want_d) { want_d = d; want = (int)t; }
	}
	*dist = want_d;
	return want;
}

// The pointer 60 px from sample t0 along the screen direction from sample t1 to t2 (side 1: ahead, -1:
// behind) or across it (side 0: to the left); false when a point is off the screen.
static bool PointerAt30(SRig& rig, size_t t0, size_t t1, size_t t2, int side, float& bx, float& by)
{
	const CFakeModel& m = *static_cast<const CFakeModel*>(rig.model);
	float x0, y0, x1, y1, x2, y2;
	if (!rig.ToScreen(PosOf(m.Sample(t0)), x0, y0) || !rig.ToScreen(PosOf(m.Sample(t1)), x1, y1) || !rig.ToScreen(PosOf(m.Sample(t2)), x2, y2)) return false;
	float ux = x2 - x1, uy = y2 - y1; const float l = sqrtf(ux * ux + uy * uy);
	if (l < 1e-3f) return false;
	ux /= l; uy /= l;
	if (side == 0) { const float t = ux; ux = -uy; uy = t; }
	else { ux *= (float)side; uy *= (float)side; }
	bx = x0 + ux * 60; by = y0 + uy * 60;
	return bx > 0 && bx < kW && by > 0 && by < kH;
}

static void drop_snaps_only_onto_a_path_that_moves()
{
	const char* head = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\n\r\n[script_event]\r\n";
	// A trail of standing samples, the pointer 60 px beside it.
	{
		CFakeModel m(std::string(head) + "waitPH(100)\r\n");
		SRig rig(&m);
		rig.Idle();
		size_t moving = 0;
		for (size_t t = 0; t < m.SampleCount(); ++t) if (SampleMoves30(m, t)) ++moving;
		CHECK(m.SampleCount() > 50 && moving == 0);
		float x, y;
		CHECK(rig.ToScreen(PosOf(m.Sample(50)), x, y));
		CHECK(NoSnap30(rig, x + 60, y));
	}
	// A trail that moves and ends (the key is held to the end).
	{
		CFakeModel m(std::string(head) + "+forward\r\nwaitPH(100)\r\n");
		SRig rig(&m);
		rig.Idle();
		const size_t last = m.SampleCount() - 1;
		CHECK(last > 60 && SampleMoves30(m, last) && SampleMoves30(m, last / 2));
		float bx, by, d;
		// 60 px ahead of the last sample along its direction: no snap, the level point.
		CHECK(PointerAt30(rig, last, last - 10, last, 1, bx, by));
		CHECK(NoSnap30(rig, bx, by));
		// 60 px beside the middle: the nearest moving sample's tick.
		CHECK(PointerAt30(rig, last / 2, last / 2 - 5, last / 2 + 5, 0, bx, by));
		const int want = NearestMoving30(m, rig, bx, by, &d);
		CHECK(want >= 0 && d > kWorldTrailPickPx * 2 && d <= kWorldSnapPathPx);
		const tased::world_detail::SPlace on = DropPlan30(rig, true, bx, by);
		CHECK(on.valid && on.trail_tick >= 0 && abs(on.trail_tick - want) <= 3);
	}
	// Stands for 30 ticks, then moves.
	{
		CFakeModel m(std::string(head) + "waitPH(30)\r\n+forward\r\nwaitPH(100)\r\n");
		SRig rig(&m);
		rig.frame = MakeFrame(V(0, 12, -22), V(0, 0, 14));        // the standing spot well inside the screen
		rig.Idle();
		CHECK(m.SampleCount() > 100 && !SampleMoves30(m, 15) && SampleMoves30(m, 90));
		size_t first = 0;
		while (first < m.SampleCount() && !SampleMoves30(m, first)) ++first;
		CHECK(first > 20 && first + 20 < m.SampleCount());
		float bx, by, d;
		// 60 px ahead of the standing spot on the side away from the moving stretch.
		CHECK(PointerAt30(rig, 15, first + 10, first, 1, bx, by));
		CHECK(NoSnap30(rig, bx, by));
		// 60 px behind the first moving sample.
		CHECK(PointerAt30(rig, first, first + 10, first, 1, bx, by));
		CHECK(NoSnap30(rig, bx, by));
		// 60 px beside the moving stretch: snap.
		CHECK(PointerAt30(rig, 80, 75, 85, 0, bx, by));
		const int want = NearestMoving30(m, rig, bx, by, &d);
		CHECK(want >= 0 && d > kWorldTrailPickPx * 2 && d <= kWorldSnapPathPx);
		const tased::world_detail::SPlace on = DropPlan30(rig, true, bx, by);
		CHECK(on.valid && on.trail_tick >= 0 && abs(on.trail_tick - want) <= 3 && SampleMoves30(m, (size_t)on.trail_tick));
	}
}

// Q1 of play test 2: a gate dropped beside the trail (not on it) with path snapping lands on the
// nearest sample's tick, as one dropped on it does; with snapping off it lands where the ray meets
// the level.
static void drop_beside_the_trail_snaps_to_the_path()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	float x0, y0, x1, y1, x, y;
	CHECK(rig.ToScreen(PosOf(m.Sample(299)), x0, y0));
	CHECK(rig.ToScreen(PosOf(m.Sample(301)), x1, y1));
	CHECK(rig.ToScreen(PosOf(m.Sample(300)), x, y));
	float nx = -(y1 - y0), ny = x1 - x0;                                      // across the path on the screen
	const float len = sqrtf(nx * nx + ny * ny); nx /= len; ny /= len;
	const float bx = x + nx * 30, by = y + ny * 30;                           // 30 px beside the trail
	SVec o, d; ScreenRay(rig.frame.view, rig.frame.proj, kW, kH, bx, by, o, d);
	CHECK(ClosestSample(m, o, d, kWorldTrailPickPx, Mul(rig.frame.view, rig.frame.proj), kW, kH) == -1);   // off the trail's pick radius
	const int nearest = ClosestSample(m, o, d, kWorldSnapPathPx, Mul(rig.frame.view, rig.frame.proj), kW, kH);
	CHECK(nearest >= 290 && nearest <= 310);
	const SVec ground = rig.GroundUnder(bx, by);
	// Snap path: the ghost stands at that sample, the drop is the insertion at that tick.
	rig.view.snap_on = true; rig.view.snap = eSnapPath;
	const int before = NodeCount(m.Document());
	rig.drag.active = true; rig.drag.element_id = eElGate; rig.drag.start_x = 100; rig.drag.start_y = 1000;
	{ SInput in = MakeInput(bx, by, 0); Hold(in); rig.Frame(in); }
	CHECK(tased::world_detail::PreviewCache().place.valid && tased::world_detail::PreviewCache().place.ghost && tased::world_detail::PreviewCache().place.trail_tick >= 0);
	CHECK(abs(tased::world_detail::PreviewCache().place.trail_tick - nearest) <= 1);
	{
		const SVec at = PosOf(m.Sample((size_t)tased::world_detail::PreviewCache().place.trail_tick));
		const tasg::SZone& gz = tased::world_detail::PreviewCache().place.zone;
		CHECK(fabsf(gz.center.x - at.x) < 0.5f && fabsf(gz.center.z - at.z) < 0.5f);
	}
	{ SInput in = MakeInput(bx, by, 0); Release(in); rig.Frame(in); }
	rig.drag.active = false;
	CHECK(NodeCount(m.Document()) == before + 1);
	CHECK(rig.view.selected_nodes.size() == 1);
	if (rig.view.selected_nodes.size() != 1) return;
	BuildNodeViews(m, rig.nodes);
	const int row = rig.RowOfNode(rig.view.selected_nodes[0]);
	CHECK(row >= 0 && abs(rig.nodes[row].tick - tased::world_detail::PreviewCache().place.trail_tick) <= 4);      // the fake gate is a zone: it is reached a few ticks before the sample
	// The planned edits are the one insertion at that tick: same text, and the nodes after it keep their ticks.
	{
		CFakeModel mref;
		SViewState vref; DefaultViewState(vref);
		STickPlace ref;
		CHECK(PlaceAtTickEdits(mref, vref, eElGate, tased::world_detail::PreviewCache().place.trail_tick, ref) && !ref.edits.empty());
		CFakeModel mrow;
		std::vector<SNodeView> rows0; BuildNodeViews(mrow, rows0);
		for (size_t e = 0; e < ref.edits.size(); ++e) mrow.Apply(ref.edits[e]);
		std::vector<SNodeView> rows1; BuildNodeViews(mrow, rows1);
		std::vector<SNodeView> rows2; BuildNodeViews(m, rows2);
		CHECK(rows1.size() == rows2.size());
		for (size_t j = 0; j < rows1.size() && j < rows2.size(); ++j) CHECK(rows1[j].tick == rows2[j].tick && rows1[j].title == rows2[j].title && rows1[j].detail == rows2[j].detail);
		for (size_t j = 0; j < rows0.size(); ++j)
			if (rows0[j].tick > tased::world_detail::PreviewCache().place.trail_tick)
			{
				bool kept = false;
				for (size_t k = 0; k < rows2.size(); ++k) if (rows2[k].tick == rows0[j].tick) kept = true;
				CHECK(kept);
			}
	}
	// Toggling the snap mode with the pointer still: the ghost follows (the cache key holds the mode).
	{
		CFakeModel m4;
		SRig rig4(&m4);
		rig4.Idle();
		rig4.view.snap_on = true; rig4.view.snap = eSnapPath;
		rig4.drag.active = true; rig4.drag.element_id = eElGate; rig4.drag.start_x = 100; rig4.drag.start_y = 1000;
		{ SInput in = MakeInput(bx, by, 0); Hold(in); rig4.Frame(in); }
		const int on_tick = tased::world_detail::PreviewCache().place.trail_tick;
		CHECK(on_tick >= 0);
		rig4.view.snap_on = false;
		{ SInput in = MakeInput(bx, by, 0); Hold(in); rig4.Frame(in); }
		CHECK(tased::world_detail::PreviewCache().place.trail_tick < 0);
		rig4.drag.active = false;
	}
	// Snap off: the level point under the pointer, as before.
	CFakeModel m2;
	SRig rig2(&m2);
	rig2.Idle();
	rig2.view.snap_on = false;
	const int before2 = NodeCount(m2.Document());
	rig2.drag.active = true; rig2.drag.element_id = eElGate;
	{ SInput in = MakeInput(bx, by, 0); Release(in); rig2.Frame(in); }
	rig2.drag.active = false;
	CHECK(NodeCount(m2.Document()) == before2 + 1);
	if (rig2.view.selected_nodes.size() != 1) { CHECK(false); return; }
	const tasg::SZone& z2 = ZoneOfNode(m2.Document(), rig2.view.selected_nodes[0]);
	CHECK(fabsf(z2.center.x - ground.x) < 0.05f && fabsf(z2.center.z - ground.z) < 0.05f);
	// Snap ground: the same.
	CFakeModel m3;
	SRig rig3(&m3);
	rig3.Idle();
	rig3.view.snap_on = true; rig3.view.snap = eSnapGround;
	rig3.drag.active = true; rig3.drag.element_id = eElGate;
	{ SInput in = MakeInput(bx, by, 0); Release(in); rig3.Frame(in); }
	rig3.drag.active = false;
	if (rig3.view.selected_nodes.size() != 1) { CHECK(false); return; }
	const tasg::SZone& z3 = ZoneOfNode(m3.Document(), rig3.view.selected_nodes[0]);
	CHECK(fabsf(z3.center.x - ground.x) < 0.05f && fabsf(z3.center.z - ground.z) < 0.05f);
}

// Q7 of play test 2: the follow camera looked through the filled faces of a large volume that it stood
// beside. A face is filled only when all its corners are in front of the camera and it takes at most
// kWorldVolumeFillMaxScreen of the world view; otherwise only the outline is drawn.
static void a_volume_face_that_would_cover_the_view_is_outlined()
{
	SBox box; box.center = V(0, 0, 0);
	box.half_axis[0] = V(2, 0, 0); box.half_axis[1] = V(0, 9, 0); box.half_axis[2] = V(0, 0, 36);     // 4 x 18 x 72 m
	const Color fill = WithAlpha(kAccent, kWorldGateFace);
	{
		// 1 m beside it, looking across it: every face is near, huge or partly behind the camera.
		const SWorldFrame fr = MakeFrame(V(3, 0, 0), V(-10, 0, 0));
		const world_detail::SCam cam(fr, 1.f);
		CWorldDrawList list;
		world_detail::BoxFaces(list, cam, box, fill);
		world_detail::BoxEdges(list, cam, box, 2, kAccentHot, kWorldGateSeeThrough);
		CHECK(list.CountColor(false, fill) == 0);
		CHECK(list.CountColor(false, kAccentHot) > 0);                              // the outline is there
	}
	{
		// 60 m away: its faces are small on the screen.
		const SWorldFrame fr = MakeFrame(V(62, 0, 0), V(-10, 0, 0));
		const world_detail::SCam cam(fr, 1.f);
		CWorldDrawList list;
		world_detail::BoxFaces(list, cam, box, fill);
		CHECK(list.CountColor(false, fill) >= 4 * 2);                               // at least two faces (counted in vertices)
	}
}

static void armed_click_places_and_disarms()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	const int before = NodeCount(m.Document());
	float x, y;
	CHECK(rig.ToScreen(PosOf(m.Sample(250)), x, y));
	rig.view.armed_element = eElGate;
	rig.Click(x, y);
	CHECK(NodeCount(m.Document()) == before + 1);
	CHECK(rig.view.armed_element == -1);
	rig.view.armed_element = eElGate;
	CHECK(rig.ToScreen(PosOf(m.Sample(200)), x, y));
	rig.Click(x, y, true);                                                   // Shift keeps it armed
	CHECK(NodeCount(m.Document()) == before + 2);
	CHECK(rig.view.armed_element == eElGate);
}

static void timer_dropped_on_trail_resolves_on_that_tick()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	std::vector<int> ticks_before;
	for (size_t i = 0; i < rig.nodes.size(); ++i) ticks_before.push_back(rig.nodes[i].tick);
	// Between the landing of the last strafe jump (its wait after landing) and the timer of 100 steps
	// after it; away from the discs, which would take the drop as a drop on their row.
	float x, y;
	CHECK(rig.ToScreen(PosOf(m.Sample(800)), x, y));
	SVec o, d; ScreenRay(rig.frame.view, rig.frame.proj, kW, kH, x, y, o, d);
	const int hovered = ClosestSample(m, o, d, kWorldTrailPickPx, Mul(rig.frame.view, rig.frame.proj), kW, kH);
	CHECK(hovered > 770 && hovered < 840);
	rig.drag.active = true; rig.drag.element_id = eElTimerSteps;
	SInput in = MakeInput(x, y, 0); Release(in); rig.Frame(in);
	rig.drag.active = false;
	BuildNodeViews(m, rig.nodes);
	CHECK(rig.nodes.size() == ticks_before.size() + 1);
	CHECK(rig.view.selected_nodes.size() == 1);
	if (rig.view.selected_nodes.size() != 1) return;
	const int row = rig.RowOfNode(rig.view.selected_nodes[0]);
	CHECK(row >= 0 && rig.nodes[row].tick == hovered);
	std::vector<int> ticks_after;
	for (size_t i = 0; i < rig.nodes.size(); ++i) if ((int)i != row) ticks_after.push_back(rig.nodes[i].tick);
	CHECK(ticks_after == ticks_before);                                       // every other row keeps its tick
}

static void drop_without_path_faces_actor()
{
	CFakeModel m;
	SRig rig(&m);
	m.Seek(0);
	rig.Idle();
	const int before = NodeCount(m.Document());
	const float x = 1700, y = 950;                                            // far from the trail
	const SVec ground = rig.GroundUnder(x, y);
	rig.drag.active = true; rig.drag.element_id = eElGate;
	SInput in = MakeInput(x, y, 0); Release(in); rig.Frame(in);
	rig.drag.active = false;
	CHECK(NodeCount(m.Document()) == before + 1);
	CHECK(rig.view.selected_nodes.size() == 1);
	if (rig.view.selected_nodes.size() != 1) return;
	const tasg::SZone& z = ZoneOfNode(m.Document(), rig.view.selected_nodes[0]);
	CHECK(fabsf(z.center.x - ground.x) < 0.05f && fabsf(z.center.z - ground.z) < 0.05f);
	CHECK(close_to(z.center.y - z.extents.y, 0, 0.02f));                      // on the ground
	const SVec actor = PosOf(m.Sample(0));
	const SVec to = Normalize(V(ground.x - actor.x, 0, ground.z - actor.z));
	CHECK(fabsf(fabsf(to.x * z.axis_width.x + to.z * z.axis_width.z) - 1) < 0.01f);   // its thin axis points at the actor
}

// ---------------------------------------------------------------------------------------------
// Ghost and badges
// ---------------------------------------------------------------------------------------------
static void ghost_at_playhead_when_actor_is_elsewhere()
{
	{
		CElsewhereModel m;
		m.Seek(300);
		SRig rig(&m);
		rig.Idle();
		CHECK(WorldState().ghost_playhead_tick == 300);
	}
	CFakeModel m;
	m.Seek(300);
	SRig rig(&m);
	rig.Idle();
	CHECK(WorldState().ghost_playhead_tick == -1);
	// Hovering the trail shows the hover ghost.
	float x, y;
	CHECK(rig.ToScreen(PosOf(m.Sample(200)), x, y));
	rig.Idle(x, y);
	CHECK(abs(rig.result.hover_tick - 200) <= 2 && WorldState().ghost_tick == rig.result.hover_tick);
}

// The actor stands at the playhead, but solid level geometry lies between the camera and its body
// (the play test's P12: at the end of the Bar path it stood under a slope): the ghost is drawn
// there, and goes again when nothing hides the body.
static void ghost_at_playhead_when_level_hides_actor()
{
	CFakeModel m;
	m.Seek(300);
	SRig rig(&m);
	rig.world.roof = true;
	rig.Idle();
	CHECK(WorldState().ghost_playhead_tick == 300);
	const size_t with_ghost = rig.list.VertexCount();
	rig.world.roof = false;
	rig.Idle();
	CHECK(WorldState().ghost_playhead_tick == -1);
	CHECK(rig.list.VertexCount() < with_ghost);                                  // the capsule was drawn
}

static bool HasBadge(const std::vector<SWorldBadge>& b, const char* text, EIcon icon, bool released)
{
	for (size_t i = 0; i < b.size(); ++i) if (b[i].text == text && b[i].icon == icon && b[i].released == released) return true;
	return false;
}

static void badges_reflect_node_items()
{
	CFakeModel m;
	std::vector<SNodeView> rows; BuildNodeViews(m, rows);
	std::vector<SWorldBadge> b;
	bool gate_seen = false, jump_seen = false, timer_seen = false;
	for (size_t i = 0; i < rows.size(); ++i)
	{
		NodeBadges(m, rows[i], b);
		CHECK((int)b.size() <= kWorldBadgeMax);
		if (!rows[i].is_jump && rows[i].node > 0 && YawItemOf(m, rows[i], 0) >= 0)
		{
			gate_seen = true;
			CHECK(HasBadge(b, "", eIconLook, false));
			CHECK(HasBadge(b, "D", eIconCount, false));
		}
		if (rows[i].is_jump && rows[i].strafed && !jump_seen)
		{
			jump_seen = true;
			CHECK(!b.empty() && b[0].icon == eIconJump);
			CHECK(HasBadge(b, "R", eIconCount, false));
		}
		if (rows[i].title == "Timer 100 steps") { timer_seen = true; CHECK(HasBadge(b, "W", eIconCount, true)); }
	}
	CHECK(gate_seen && jump_seen && timer_seen);
	// More than five: five badges, the last "+n".
	CFakeModel many("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\n\r\n[script_event]\r\n"
	                "waitPH(5); +forward; +moveleft; +back; +moveright; +crouch; +walk; +leanleft\r\n");
	BuildNodeViews(many, rows);
	CHECK(rows.size() == 2);
	if (rows.size() != 2) return;
	NodeBadges(many, rows[1], b);
	CHECK((int)b.size() == kWorldBadgeMax);
	CHECK(b.size() == 5 && b[4].text == "+3" && b[0].text == "W" && b[1].text == "A");
}

// ---------------------------------------------------------------------------------------------
// Fix round 1
// ---------------------------------------------------------------------------------------------
// A tile dragged from the real palette into the world: the gate node exists and is selected, and
// the ghost gate was drawn on the frames between.
static void real_palette_drop_is_placed()
{
	CFakeModel m;
	SRig rig(&m);
	rig.palette = true;
	rig.view.palette_tab = eTabTriggers;
	rig.Idle();
	int t = -1;
	for (size_t i = 0; i < PanelState().pal_tile_ids.size(); ++i) if (PanelState().pal_tile_ids[i] == eElGate) t = (int)i;
	CHECK(t >= 0);
	if (t < 0) return;
	const SRect tile = PanelState().pal_tile_rects[t];
	float x, y;
	CHECK(rig.ToScreen(PosOf(m.Sample(300)), x, y) && y < 840);
	const int before = NodeCount(m.Document());
	const float tx = (tile.x0 + tile.x1) * 0.5f, ty = (tile.y0 + tile.y1) * 0.5f;
	{ SInput in = MakeInput(tx, ty, 0); rig.Frame(in); }
	{ SInput in = MakeInput(tx, ty, 0); Press(in); rig.Frame(in); }
	int ghost_frames = 0;
	const Color ghost = WithAlpha(kAccent, kWorldGateFaceSel);
	for (int k = 1; k <= 6; ++k)
	{
		SInput in = MakeInput(tx + (x - tx) * k / 6.f, ty + (y - ty) * k / 6.f, 0); Hold(in); rig.Frame(in);
		if (k >= 5 && rig.list.CountColor(false, ghost) > 0) ++ghost_frames;
	}
	CHECK(rig.drag.active);
	CHECK(ghost_frames == 2);
	{ SInput in = MakeInput(x, y, 0); Release(in); rig.Frame(in); }
	rig.Idle(x, y);
	CHECK(NodeCount(m.Document()) == before + 1);
	CHECK(rig.view.selected_nodes.size() == 1);
	if (rig.view.selected_nodes.size() == 1)
	{
		const tasg::SZone& z = ZoneOfNode(m.Document(), rig.view.selected_nodes[0]);
		CHECK(fabsf(z.center.x - m.Sample(300).pos[0]) < 0.3f);
	}
	CHECK(!rig.drag.active);
}

// A drop released over an open popup above the world (the main menu) does not land in the world.
static void drop_over_a_popup_is_not_placed()
{
	CFakeModel m;
	SRig rig(&m);
	rig.palette = true;
	rig.view.palette_tab = eTabTriggers;
	rig.Idle();
	int t = -1;
	for (size_t i = 0; i < PanelState().pal_tile_ids.size(); ++i) if (PanelState().pal_tile_ids[i] == eElGate) t = (int)i;
	CHECK(t >= 0);
	if (t < 0) return;
	const SRect tile = PanelState().pal_tile_rects[t];
	float x, y;
	CHECK(rig.ToScreen(PosOf(m.Sample(300)), x, y) && y < 840);
	rig.popup = true; rig.popup_rect = MakeRect(x - 80, y - 60, 200, 160);
	const int before = NodeCount(m.Document());
	const float tx = (tile.x0 + tile.x1) * 0.5f, ty = (tile.y0 + tile.y1) * 0.5f;
	{ SInput in = MakeInput(tx, ty, 0); rig.Frame(in); }
	{ SInput in = MakeInput(tx, ty, 0); Press(in); rig.Frame(in); }
	for (int k = 1; k <= 6; ++k) { SInput in = MakeInput(tx + (x - tx) * k / 6.f, ty + (y - ty) * k / 6.f, 0); Hold(in); rig.Frame(in); }
	{ SInput in = MakeInput(x, y, 0); Release(in); rig.Frame(in); }
	rig.Idle(x, y);
	CHECK(NodeCount(m.Document()) == before);
	CHECK(!rig.drag.active);
}

// The predicted path's motion, sample by sample (what an exported trace holds).
static bool SameMotion(const IEditorModel& a, const std::vector<SSample>& b)
{
	if (a.SampleCount() != b.size()) return false;
	for (size_t i = 0; i < b.size(); ++i)
	{
		const SSample& s = a.Sample(i);
		for (int k = 0; k < 3; ++k) if (s.pos[k] != b[i].pos[k] || s.vel[k] != b[i].vel[k]) return false;
		if (s.yaw != b[i].yaw || s.mstate_wishful != b[i].mstate_wishful || s.airborne != b[i].airborne) return false;
	}
	return true;
}

static std::vector<SSample> MotionOf(const IEditorModel& m)
{
	std::vector<SSample> out;
	for (size_t i = 0; i < m.SampleCount(); ++i) out.push_back(m.Sample(i));
	return out;
}

// The one insertion at a tick (PlaceAtTickEdits, the play test's P1 and P20), for each case: a tick in
// the air of a jump, a tick on an ordinary stretch, the tick of a gate (T and Y), a tick just before a
// gate. Every placed element resolves, at the latest a tick after the tick it was placed at (a gate
// of the fake model's thickness can resolve a little before), and the gate it follows keeps its tick.
static bool ApplyAll(CFakeModel& m, const std::vector<SEdit>& edits)
{
	bool ok = true;
	m.BeginEditGroup();
	for (size_t i = 0; i < edits.size() && ok; ++i) ok = m.Apply(edits[i]);
	m.EndEditGroup();
	return ok;
}

static bool IsGateNode(const SDocument& doc, int node)
{
	std::vector<SNode> n; BuildNodes(doc, n);
	return node > 0 && node < (int)n.size() && doc.items[n[node].wait_item].info.opcode == tasg::opWaitZone;
}

static int RowTickOfNode(const std::vector<SNodeView>& rows, int node)
{
	for (size_t i = 0; i < rows.size(); ++i) if (rows[i].node == node) return rows[i].tick;
	return -2;
}

// The ticks of every node's wait, -2 for node 0.
static std::vector<int> NodeTicks(const IEditorModel& m)
{
	std::vector<SNode> n; BuildNodes(m.Document(), n);
	std::vector<int> out;
	for (size_t k = 0; k < n.size(); ++k) out.push_back(k ? m.TokenTick(n[k].wait_item) : -2);
	return out;
}

// A drop on a tick in the air of a jump goes into that jump (fix round 1 of Task 16): the new gate
// stands between the jump's airborne() and ground() at the dropped sample, it is reached there, the
// landing and the path stay as they were, and a toast says that the jump is single rows now.
static void drop_in_mid_air_goes_into_the_jump()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	int jump = -1;
	for (size_t i = 0; i < rig.nodes.size() && jump < 0; ++i)
		if (rig.nodes[i].is_jump && rig.nodes[i].reached && rig.nodes[i].tick_landing - rig.nodes[i].tick > 20) jump = (int)i;
	CHECK(jump >= 0);
	if (jump < 0) return;
	const SNodeView v = rig.nodes[jump];
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	const int air = m.TokenTick(nodes[v.node].wait_item);
	CHECK(air > v.tick);
	// Hover a mid-air tick: try the ticks of the air time until one is picked (discs may cover some).
	int hovered = -1; float x = 0, y = 0;
	for (int t = air + 5; t < v.tick_landing - 3 && hovered < 0; t += 3)
	{
		if (!rig.ToScreen(PosOf(m.Sample(t)), x, y)) continue;
		rig.view.armed_element = eElGate;
		rig.Idle(x, y);
		SVec o, d; ScreenRay(rig.frame.view, rig.frame.proj, kW, kH, x, y, o, d);
		const int h = ClosestSample(m, o, d, kWorldTrailPickPx, Mul(rig.frame.view, rig.frame.proj), kW, kH);
		if (h > air + kPlaceGateLeadTicks && h < v.tick_landing - kPlaceGateLeadTicks && world_detail::DiscAt(world_detail::Storage(), x, y, kWorldDiscR + kWorldHitPadPx) < 0) hovered = h;
	}
	CHECK(hovered >= 0);
	if (hovered < 0) return;
	const std::vector<SSample> motion = MotionOf(m);
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle(x, y);
	CHECK(FindText(log, "after the jump") == 0);                              // no hint: it goes where it is dropped
	PanelState().toast_texts.clear();
	rig.Click(x, y);
	rig.ctx.Draw().SetLog(0);
	CHECK(PanelState().toast_texts.size() == 1);
	BuildNodeViews(m, rig.nodes);
	BuildNodes(m.Document(), nodes);
	CHECK(IsGateNode(m.Document(), v.node + 1) && m.Document().items[nodes[v.node + 2].wait_item].info.opcode == tasg::opWaitGround);
	CHECK(m.TokenTick(nodes[v.node + 2].wait_item) == v.tick_landing);
	CHECK(SameMotion(m, motion));
	CHECK(rig.view.selected_nodes.size() == 1);
	if (rig.view.selected_nodes.size() == 1)
	{
		CHECK(rig.view.selected_nodes[0] == v.node + 1);
		const int row = rig.RowOfNode(rig.view.selected_nodes[0]);
		CHECK(row >= 0 && rig.nodes[row].reached && rig.nodes[row].tick >= hovered - 3 && rig.nodes[row].tick <= hovered + 1);
	}
}

// A path whose samples from tick 100 on belong to an older text (a simulation in progress).
struct CSimulatingModel : public CFakeModel { virtual size_t SimulatedTo() const { return 100; } };

static void place_at_tick_waits_for_the_simulation()
{
	CSimulatingModel m;
	SViewState view; DefaultViewState(view);
	STickPlace p;
	CHECK(!PlaceAtTickEdits(m, view, eElGate, 150, p) && p.pending && p.edits.empty());
	CHECK(!PlaceAtTickEdits(m, view, eElTimerSteps, 100, p) && p.pending);
	CHECK(PlaceAtTickEdits(m, view, eElGate, 60, p) && !p.pending && !p.edits.empty());
}

// A run whose front is at front (fix round 1 of Task 16): the samples from front on are older ones
// (count of them in all) or not there (count == front), and a wait that resolved at or after front
// reads -1, as the session's model reports a re-simulation by checkpoint and a path cut at the front.
struct CFrontModel : public CFakeModel {
	size_t front, count; bool simulating;
	CFrontModel() : front(0), count(0), simulating(true) {}
	virtual size_t SampleCount() const { return count < CFakeModel::SampleCount() ? count : CFakeModel::SampleCount(); }
	virtual size_t SimulatedTo() const { return front; }
	virtual int TokenTick(int item) const { const int t = CFakeModel::TokenTick(item); return t >= (int)front ? -1 : t; }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); if (simulating) out.status = eStatusSimulating; }
};

static void place_at_tick_past_the_front()
{
	SViewState view; DefaultViewState(view);
	STickPlace p;
	// The path was cut at the front and grows again: a tick past its end is beyond the front, not its last sample.
	{
		CFrontModel m; m.front = m.count = 150;
		CHECK(!PlaceAtTickEdits(m, view, eElGate, 300, p) && p.pending && p.edits.empty());
		CHECK(!PlaceAtTickEdits(m, view, eElTimerSteps, 150, p) && p.pending);
		CHECK(PlaceAtTickEdits(m, view, eElGate, 60, p) && !p.pending);
		CHECK(!TickIsPlaceable(m, 150) && !TickIsPlaceable(m, 5000) && TickIsPlaceable(m, 149) && !TickIsPlaceable(m, -1));
		// A run that stopped before the end (a work range): the samples after the front are not drawn either.
		m.front = 100; m.simulating = false;
		CHECK(!TickIsPlaceable(m, 100) && !TickIsPlaceable(m, 149) && TickIsPlaceable(m, 99));
		m.front = 150;
		// The same path complete: a tick past its end is its last sample.
		m.simulating = false;
		CHECK(TickIsPlaceable(m, 5000));
		CHECK(PlaceAtTickEdits(m, view, eElTimerSteps, 300, p) && !p.pending && p.tick == 149);
	}
	// A jump the front is inside: it took off, its landing is not known yet.
	CFakeModel plain;
	std::vector<SNodeView> rows; BuildNodeViews(plain, rows);
	int jump = -1;
	for (size_t i = 0; i < rows.size() && jump < 0; ++i) if (rows[i].is_jump && rows[i].reached && rows[i].tick_landing - rows[i].tick > 20 && rows[i].tick > 10) jump = (int)i;
	CHECK(jump >= 0);
	if (jump < 0) return;
	std::vector<SNode> nodes; BuildNodes(plain.Document(), nodes);
	const int air = plain.TokenTick(nodes[rows[jump].node].wait_item), land = rows[jump].tick_landing;
	{
		CFrontModel m; m.front = (size_t)((air + land) / 2); m.count = plain.SampleCount();
		CHECK(!PlaceAtTickEdits(m, view, eElGate, air + 2, p) && p.pending && p.edits.empty());
		CHECK(!PlaceAtTickEdits(m, view, eElTimerSteps, rows[jump].tick, p) && p.pending);
		CHECK(PlaceAtTickEdits(m, view, eElGate, rows[jump].tick - 5, p) && !p.pending);      // before the take-off: known
		// A prediction that stopped there (no simulation runs): nothing waits for that jump.
		m.simulating = false;
		CHECK(PlaceAtTickEdits(m, view, eElGate, air + 2, p) && !p.pending);
	}
}

// Fix round 2 of Task 16: an element dropped in the air that is two edits (a gate with Crouch on it)
// is one undo step through the panel's own application of the edits.
static void crouch_dropped_in_the_air_is_one_undo_step()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	int jump = -1;
	for (size_t i = 0; i < rig.nodes.size() && jump < 0; ++i)
		if (rig.nodes[i].is_jump && rig.nodes[i].reached && rig.nodes[i].tick_landing - rig.nodes[i].tick > 20) jump = (int)i;
	CHECK(jump >= 0);
	if (jump < 0) return;
	const SNodeView v = rig.nodes[jump];
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	const int air = m.TokenTick(nodes[v.node].wait_item);
	const std::string before = WriteScript(m.Document());
	int hovered = -1; float x = 0, y = 0;
	for (int t = air + 5; t < v.tick_landing - 3 && hovered < 0; t += 3)
	{
		if (!rig.ToScreen(PosOf(m.Sample(t)), x, y)) continue;
		rig.view.armed_element = eElCrouch;
		rig.Idle(x, y);
		SVec o, d; ScreenRay(rig.frame.view, rig.frame.proj, kW, kH, x, y, o, d);
		const int h = ClosestSample(m, o, d, kWorldTrailPickPx, Mul(rig.frame.view, rig.frame.proj), kW, kH);
		if (h > air + kPlaceGateLeadTicks && h < v.tick_landing - kPlaceGateLeadTicks && world_detail::DiscAt(world_detail::Storage(), x, y, kWorldDiscR + kWorldHitPadPx) < 0) hovered = h;
	}
	CHECK(hovered >= 0);
	if (hovered < 0) return;
	rig.Click(x, y);
	CHECK(WriteScript(m.Document()) != before && m.Document().items.size() > 0);
	BuildNodes(m.Document(), nodes);
	CHECK(IsGateNode(m.Document(), v.node + 1));
	CHECK(m.Undo() && WriteScript(m.Document()) == before);          // one step gives the jump back
}

// Fix round 2 of Task 16: nothing simulates the path (a run that stopped at a work range's end before
// the tick): the refusal says so (stopped), where a run in progress says pending only.
static void place_at_tick_past_a_stopped_run_says_so()
{
	SViewState view; DefaultViewState(view);
	STickPlace p;
	CFrontModel m; m.front = 100; m.count = 300;
	m.simulating = false;
	CHECK(!PlaceAtTickEdits(m, view, eElGate, 150, p) && p.pending && p.stopped && p.edits.empty());
	CHECK(PlaceAtTickEdits(m, view, eElGate, 60, p) && !p.pending && !p.stopped);
	m.simulating = true;
	CHECK(!PlaceAtTickEdits(m, view, eElGate, 150, p) && p.pending && !p.stopped);
}

// Fix round 2 of Task 16: an element placed on a tick inside a plain timer wait splits that wait: the
// sum of the ticks stays, every later node keeps its tick and the path is the same.
// E-I5 (Task 20 of plan 2): waitPH(n) waits n physics steps, ceil(n / L) ticks at a tick length of L
// steps. At L = 2 (20 ms a tick) waitPH(100) takes 50 ticks: a timer dropped on tick 30 of it and a gate
// reached on tick 30 leave every later item on its tick, and taking the gate out again gives the text
// back byte for byte. A count that is not a whole number of ticks is split as well (fix round 1); Alt and
// the wheel change a waitPH by one tick, L steps.
static void a_placed_element_counts_a_wait_in_physics_steps()
{
	const std::string head =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\n";
	const std::string text = head + "waitPH(100); -forward\r\nwaitPH(40)\r\n";
	CFakeModel m(text);
	m.SetTickLength(2);
	SRig rig(&m);
	rig.Idle();
	const std::vector<int> ticks_before = NodeTicks(m);
	CHECK(ticks_before.size() == 3 && ticks_before[1] == 50 && ticks_before[2] == 70);
	const std::vector<SSample> motion = MotionOf(m);
	const int elements[2] = { eElTimerSteps, eElGate };
	for (int e = 0; e < 2; ++e)
	{
		CFakeModel copy(text);
		copy.SetTickLength(2);
		STickPlace q;
		CHECK(PlaceAtTickEdits(copy, rig.view, elements[e], 30, q));
		CHECK(ApplyAll(copy, q.edits));
		const std::vector<int> ticks = NodeTicks(copy);
		CHECK(ticks.size() == ticks_before.size() + 1);
		if (ticks.size() != ticks_before.size() + 1) continue;
		if (e == 0) CHECK(ticks[q.select_node] == 30);                   // the timer resolves on the tick it was dropped on
		else CHECK(ticks[q.select_node] >= 28 && ticks[q.select_node] <= 30);
		std::vector<int> rest = ticks; rest.erase(rest.begin() + q.select_node);
		CHECK(rest == ticks_before);
		CHECK(SameMotion(copy, motion));
		if (e == 1)
		{
			std::vector<SEdit> edits;
			CHECK(CostGivenBackEdits(copy, std::vector<int>(1, q.select_node), edits));
			edits.push_back(MakeEdit(eEditDeleteNode, q.select_node));
			CHECK(ApplyAll(copy, edits));
			CHECK(WriteScript(copy.Document()) == text);
			CHECK(NodeTicks(copy) == ticks_before);
		}
	}
	// Fix round 1 of Task 20: a count that is not a whole number of ticks is placed into as well, and keeps
	// the timing: ceil((n - c L) / L) = ceil(n / L) - c. waitPH(101) at L = 2 (51 ticks), waitPH(100) at
	// L = 3 (34 ticks), waitPH(101) at L = 4 (26 ticks): a timer and a gate keep every later node on its
	// tick, and the gate taken out again gives the text back byte for byte.
	{
		const int counts[3] = { 101, 100, 101 }, lengths[3] = { 2, 3, 4 }, at[3] = { 30, 10, 15 };
		for (int c = 0; c < 3; ++c)
		{
			char wait[64]; snprintf(wait, sizeof(wait), "waitPH(%d); -forward\r\nwaitPH(41)\r\n", counts[c]);
			const std::string odd_text = head + wait;
			const int L = lengths[c];
			CFakeModel odd(odd_text);
			odd.SetTickLength(L);
			const std::vector<int> odd_before = NodeTicks(odd);
			CHECK(odd_before.size() == 3 && odd_before[1] == (counts[c] + L - 1) / L && odd_before[2] == odd_before[1] + (41 + L - 1) / L);
			const std::vector<SSample> odd_motion = MotionOf(odd);
			for (int e = 0; e < 2; ++e)
			{
				CFakeModel copy(odd_text);
				copy.SetTickLength(L);
				STickPlace q;
				CHECK(PlaceAtTickEdits(copy, rig.view, elements[e], at[c], q) && q.refused == 0);
				CHECK(ApplyAll(copy, q.edits));
				const std::vector<int> ticks = NodeTicks(copy);
				CHECK(ticks.size() == odd_before.size() + 1);
				if (ticks.size() != odd_before.size() + 1) continue;
				if (e == 0) CHECK(ticks[q.select_node] == at[c]);                // the timer resolves on the tick it was dropped on
				else CHECK(ticks[q.select_node] >= at[c] - 2 && ticks[q.select_node] <= at[c]);
				std::vector<int> rest = ticks; rest.erase(rest.begin() + q.select_node);
				CHECK(rest == odd_before);
				CHECK(SameMotion(copy, odd_motion));
				if (e == 1)
				{
					std::vector<SEdit> edits;
					CHECK(CostGivenBackEdits(copy, std::vector<int>(1, q.select_node), edits));
					edits.push_back(MakeEdit(eEditDeleteNode, q.select_node));
					CHECK(ApplyAll(copy, edits));
					CHECK(WriteScript(copy.Document()) == odd_text);
					CHECK(NodeTicks(copy) == odd_before);
				}
			}
		}
	}
	// Alt and the wheel on the selected timer: one tick, two steps.
	rig.view.selected_nodes.assign(1, 1);
	rig.Idle();
	SInput in = MakeInput(900, 500, 0); in.alt = true; in.wheel = 1;
	rig.Frame(in);
	std::vector<SNode> n; BuildNodes(m.Document(), n);
	CHECK(m.Document().items[n[1].wait_item].info.value == 102.f);
}

static void place_inside_a_plain_timer_keeps_the_timing()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(50)\r\nwaitPH(40)\r\nwaitPH(30)\r\nwaitPH(20)\r\n";
	CFakeModel m(text);
	SRig rig(&m);
	rig.Idle();
	const std::vector<int> ticks_before = NodeTicks(m);
	const std::vector<SSample> motion = MotionOf(m);
	const int elements[3] = { eElGate, eElTimerSteps, eElTimerMs };
	int placed = 0;
	for (int t = 53; t < 130; t += 6)
		for (int e = 0; e < 3; ++e)
		{
			CFakeModel copy(text);
			STickPlace q;
			CHECK(PlaceAtTickEdits(copy, rig.view, elements[e], t, q));
			CHECK(ApplyAll(copy, q.edits));
			const std::vector<int> ticks = NodeTicks(copy);
			CHECK(ticks.size() == ticks_before.size() + 1);
			if (ticks.size() != ticks_before.size() + 1) continue;
			std::vector<int> rest = ticks; rest.erase(rest.begin() + q.select_node);
			CHECK(rest == ticks_before);
			CHECK(SameMotion(copy, motion));
			++placed;
		}
	CHECK(placed > 30);
}

static void place_at_tick_inside_a_jump_and_on_gates()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	// A tick in the air of a reached jump: into the jump, at that tick, between its airborne() and ground().
	int jump = -1;
	for (size_t i = 0; i < rig.nodes.size() && jump < 0; ++i)
		if (rig.nodes[i].is_jump && rig.nodes[i].reached && rig.nodes[i].tick_landing - rig.nodes[i].tick > 20) jump = (int)i;
	CHECK(jump >= 0);
	if (jump < 0) return;
	const SNodeView v = rig.nodes[jump];
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	const int air = m.TokenTick(nodes[v.node].wait_item), land = v.tick_landing;
	CHECK(air > v.tick && land > air + 10);
	const int mid = (air + land) / 2;
	const std::vector<int> ticks_before = NodeTicks(m);
	const std::vector<SSample> motion = MotionOf(m);
	const int elements[4] = { eElGate, eElTimerSteps, eElTimerMs, eElCrouch };
	for (int e = 0; e < 4; ++e)
	{
		CFakeModel copy;
		STickPlace q;
		CHECK(PlaceAtTickEdits(copy, rig.view, elements[e], mid, q));
		CHECK(q.into_jump && !q.after_jump && q.after == v.node && q.wait_from == air && q.select_node == v.node + 1);
		CHECK(q.edits.size() >= 1 && q.edits[0].kind == eEditInsertNode && q.edits[0].a == v.node && q.edits[0].b == 1);
		if (elements[e] == eElGate) CHECK(q.gate && q.tick == mid && fabsf(q.zone.center.x - copy.Sample((size_t)mid).pos[0]) < 0.001f && q.zone.pitch_deg == 0.f);
		if (elements[e] == eElTimerSteps) CHECK(q.tick == mid && q.edits[0].text == "waitPH(" + std::to_string(mid - air) + ")");
		if (elements[e] == eElCrouch) CHECK(q.edits.size() == 2 && q.edits[1].a == v.node + 1);
		CHECK(ApplyAll(copy, q.edits));
		// The new node resolves at the tick; the landing and every other node keep their ticks; the path is the same.
		const std::vector<int> ticks = NodeTicks(copy);
		CHECK(ticks.size() == ticks_before.size() + 1);
		if (ticks.size() == ticks_before.size() + 1)
		{
			const int t = ticks[v.node + 1];
			CHECK(t >= mid - 3 && t <= mid + 1 && t > air && t < land);
			std::vector<int> rest = ticks; rest.erase(rest.begin() + v.node + 1);
			CHECK(rest == ticks_before);
		}
		if (elements[e] != eElCrouch) CHECK(SameMotion(copy, motion));             // a key pressed there moves the actor otherwise
		int row = -1, free_item = -1;
		CFakeModel fresh;
		CHECK(PlacementResult(fresh.Document(), q.edits, row, free_item) && row == v.node + 1);
		// One undo step gives the jump back.
		CHECK(copy.Undo() && WriteScript(copy.Document()) == WriteScript(m.Document()));
	}
	// A tick before the airborne() resolves counts as the first tick in the air; the last tick before
	// the landing is kPlaceGateLeadTicks before it.
	{
		CFakeModel copy;
		STickPlace q;
		CHECK(PlaceAtTickEdits(copy, rig.view, eElGate, v.tick, q) && q.into_jump && q.tick == air + kPlaceGateLeadTicks);
		CHECK(PlaceAtTickEdits(copy, rig.view, eElTimerSteps, land - 1, q) && q.into_jump && q.tick == land - kPlaceGateLeadTicks);
	}
	// A jump element and an airborne() wait go after the jump, to the tick its last wait resolved on; a
	// gate on the landing tick splits the wait after landing (place_in_the_wait_after_landing_keeps_the_timing).
	{
		CFakeModel copy;
		STickPlace q;
		CHECK(PlaceAtTickEdits(copy, rig.view, eElJump, mid, q) && q.after_jump && !q.into_jump && q.wait_from == v.tick_end);
		CHECK(PlaceAtTickEdits(copy, rig.view, eElAirborne, mid, q) && q.after_jump && !q.into_jump);
		if (v.tick_end > land)
		{
			CHECK(PlaceAtTickEdits(copy, rig.view, eElGate, land, q));
			CHECK(q.into_wait && !q.after_jump && !q.into_jump && q.after == v.node + 1 && q.wait_from == land);
			CHECK(PlaceAtTickEdits(copy, rig.view, eElJump, land, q) && q.after_jump && !q.into_wait && q.wait_from == v.tick_end);
		}
	}
	// The tick of a gate (T and Y): the new element goes after that gate, and the gate keeps its tick.
	BuildNodeViews(m, rig.nodes);
	int gate = -1;
	for (size_t i = 0; i < rig.nodes.size() && gate < 0; ++i)
		if (!rig.nodes[i].is_jump && rig.nodes[i].node > 0 && rig.nodes[i].reached && IsGateNode(m.Document(), rig.nodes[i].node)) gate = (int)i;
	CHECK(gate >= 0);
	if (gate < 0) return;
	const int gate_node = rig.nodes[gate].node, gate_tick = rig.nodes[gate].tick;
	for (int element = 0; element < 2; ++element)
	{
		CFakeModel copy;
		STickPlace q;
		CHECK(PlaceAtTickEdits(copy, rig.view, element == 0 ? eElTimerSteps : eElGate, gate_tick, q));
		CHECK(q.after == gate_node && q.wait_from == gate_tick);
		CHECK(element == 0 ? q.tick == gate_tick + 1 : q.tick == gate_tick + kPlaceGateLeadTicks);
		CHECK(ApplyAll(copy, q.edits));
		std::vector<SNodeView> rows; BuildNodeViews(copy, rows);
		CHECK(RowTickOfNode(rows, gate_node) == gate_tick);
		const int t = RowTickOfNode(rows, q.select_node);
		CHECK(t >= q.wait_from && t <= q.tick + 1);          // resolves, at the latest a tick after its own (a thick gate earlier)
	}
	// A timer that resolves kPlaceGateLeadTicks before a gate stays before it, and the gate still resolves.
	{
		CFakeModel copy;
		STickPlace q;
		CHECK(PlaceAtTickEdits(copy, rig.view, eElTimerSteps, gate_tick - kPlaceGateLeadTicks, q));
		CHECK(q.after != gate_node && q.tick == gate_tick - kPlaceGateLeadTicks);
		CHECK(ApplyAll(copy, q.edits));
		std::vector<SNodeView> rows; BuildNodeViews(copy, rows);
		CHECK(RowTickOfNode(rows, gate_node) >= q.tick);
	}
	// An ordinary stretch: a gate stands at the tick itself and resolves there.
	{
		CFakeModel copy;
		STickPlace q;
		const int t0 = gate_tick > 40 ? gate_tick - 20 : gate_tick + 20;
		CHECK(PlaceAtTickEdits(copy, rig.view, eElGate, t0, q));
		CHECK(!q.after_jump && !q.into_jump);
		if (t0 >= q.wait_from + kPlaceGateLeadTicks) CHECK(q.tick == t0);
		CHECK(ApplyAll(copy, q.edits));
		std::vector<SNodeView> rows; BuildNodeViews(copy, rows);
		const int t = RowTickOfNode(rows, q.select_node);
		CHECK(t >= q.wait_from && t <= q.tick + 1);          // resolves, at the latest a tick after its own (a thick gate earlier)
	}
}

// Fix round 2: an element placed on a tick of a jump's wait after landing splits that wait, so the
// sum of the ticks stays: in a chain of three jumps every later node keeps its tick and the path is the
// same, on each tick of the window and for each kind of element.
static void place_in_the_wait_after_landing_keeps_the_timing()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(10); +jump; airborne(); -jump; ground(); waitPH(6)\r\n"
		"+jump; airborne(); -jump; ground(); waitPH(5)\r\n+jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(20)\r\n";
	CFakeModel m(text);
	CHECK(!m.Document().read_only);
	SRig rig(&m);
	rig.Idle();
	const std::vector<int> ticks_before = NodeTicks(m);
	const std::vector<SSample> motion = MotionOf(m);
	std::vector<SNodeView> rows; BuildNodeViews(m, rows);
	int jumps = 0, placed = 0;
	const int elements[3] = { eElGate, eElTimerSteps, eElTimerMs };
	for (size_t r = 0; r < rows.size(); ++r)
	{
		if (!rows[r].is_jump || rows[r].tick_landing < 0 || rows[r].tick_end <= rows[r].tick_landing + 1) continue;
		++jumps;
		const int land = rows[r].tick_landing, end = rows[r].tick_end;
		for (int t = land; t < end; ++t)
			for (int e = 0; e < 3; ++e)
			{
				CFakeModel copy(text);
				STickPlace q;
				CHECK(PlaceAtTickEdits(copy, rig.view, elements[e], t, q));
				CHECK(q.into_wait && !q.into_jump && !q.after_jump && q.after == rows[r].node + 1 && q.select_node == rows[r].node + 2);
				CHECK(q.edits.size() == 1 && q.edits[0].kind == eEditInsertNode && q.edits[0].b == 2 && q.edits[0].c == 2);
				CHECK(q.tick > land && q.tick < end);
				CHECK(ApplyAll(copy, q.edits));
				const std::vector<int> ticks = NodeTicks(copy);
				CHECK(ticks.size() == ticks_before.size() + 1);
				if (ticks.size() != ticks_before.size() + 1) continue;
				const int resolved = ticks[rows[r].node + 2];
				CHECK(resolved > land && resolved < end && resolved >= q.tick - 1 && resolved <= q.tick + 1);
				std::vector<int> rest = ticks; rest.erase(rest.begin() + rows[r].node + 2);
				CHECK(rest == ticks_before);
				CHECK(SameMotion(copy, motion));
				CHECK(copy.Undo() && WriteScript(copy.Document()) == text);
				++placed;
			}
	}
	CHECK(jumps == 3 && placed > 30);
	// A wait after landing of one tick cannot give a tick up, and after the jump the next take-off of the
	// chain follows: a wait there would move everything after it, so nothing is placed and the toast
	// says why (the ruling of Task 18 of plan 2; before, the element went after the jump).
	{
		const std::string one = text.substr(0, text.find("waitPH(6)")) + "waitPH(1)" + text.substr(text.find("waitPH(6)") + 9);
		CFakeModel short_wait(one);
		std::vector<SNodeView> rs; BuildNodeViews(short_wait, rs);
		size_t first = 0;
		while (first < rs.size() && !rs[first].is_jump) ++first;
		CHECK(first < rs.size() && rs[first].tick_end == rs[first].tick_landing + 1);
		for (int e = 0; e < 3 && first < rs.size(); ++e)
		{
			STickPlace q;
			CHECK(!PlaceAtTickEdits(short_wait, rig.view, elements[e], rs[first].tick_landing, q) && q.edits.empty() && !q.pending && q.refused == kPlaceShortWaitText);
		}
		// The last jump of the chain is followed by a plain timer: it gives up the tick, the element goes after the jump.
		const std::string last = one.substr(0, one.find("waitPH(4)")) + "waitPH(1)" + one.substr(one.find("waitPH(4)") + 9);
		CFakeModel last_wait(last);
		BuildNodeViews(last_wait, rs);
		size_t third = rs.size();
		for (size_t i = 0, k = 0; i < rs.size(); ++i) if (rs[i].is_jump && k++ == 2) third = i;
		CHECK(third < rs.size() && rs[third].tick_end == rs[third].tick_landing + 1);
		STickPlace q;
		if (third < rs.size()) CHECK(PlaceAtTickEdits(last_wait, rig.view, eElGate, rs[third].tick_landing, q) && q.after_jump && !q.into_wait && !q.refused);
	}
}

// The ruling of Task 18 of plan 2 for a jump too short for a wait in its air: a timer or a gate on its
// air is not placed when the wait after the jump would move what follows (the toast says why).
static void a_jump_too_short_for_a_wait_refuses_it()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(10); +jump; airborne(); -jump; ground()\r\n"
		"+jump; airborne(); -jump; ground(); waitPH(5)\r\nwaitPH(20)\r\n";
	// The fake model's jumps fly long: its airborne() of the first jump is made to resolve a tick before
	// the landing, which leaves no tick in the air for a wait.
	struct CShortAirModel : public CFakeModel {
		int air_item, air_tick;
		explicit CShortAirModel(const std::string& t) : CFakeModel(t), air_item(-1), air_tick(-1) {}
		virtual int TokenTick(int item) const { return item == air_item ? air_tick : CFakeModel::TokenTick(item); }
	};
	CShortAirModel m(text);
	SViewState view; DefaultViewState(view);
	std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
	std::vector<SJump> jumps; FindJumps(m.Document(), nodes, jumps);
	CHECK(jumps.size() == 2);
	if (jumps.size() != 2) return;
	const int node = jumps[0].node;
	const int from = m.TokenTick(nodes[node].wait_item), land = m.TokenTick(nodes[node + 2].wait_item);
	CHECK(from >= 0 && land > from + 2);
	m.air_item = nodes[node + 1].wait_item; m.air_tick = land - 1;
	const std::string before = WriteScript(m.Document());
	const int elements[3] = { eElGate, eElTimerSteps, eElTimerMs };
	for (int t = from; t < land; ++t)
		for (int e = 0; e < 3; ++e)
		{
			STickPlace q;
			CHECK(!PlaceAtTickEdits(m, view, elements[e], t, q) && q.refused == kPlaceShortAirText && q.edits.empty() && !q.pending);
		}
	CHECK(WriteScript(m.Document()) == before);
	// A jump on that tick is not a wait: it goes after the jump as before.
	STickPlace q;
	CHECK(PlaceAtTickEdits(m, view, eElJump, from + 1, q) && q.after_jump && !q.refused);
}

// Fix round 3 of Task 16: only an element that writes a gate gives the gate's cost to the wait that
// follows. ground() (a trigger wait) writes no zone: it costs its own tick and moves nothing else far.
static void a_trigger_wait_in_a_plain_timer_moves_nothing_but_its_own_tick()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(50)\r\nwaitPH(40)\r\nwaitPH(30)\r\nwaitPH(20)\r\n";
	CFakeModel m(text);
	SRig rig(&m);
	rig.Idle();
	const std::vector<int> ticks_before = NodeTicks(m);
	int placed = 0;
	for (int t = 59; t < 130; t += 7)
	{
		CFakeModel copy(text);
		STickPlace q;
		CHECK(PlaceAtTickEdits(copy, rig.view, eElGround, t, q));
		CHECK(q.edits.size() >= 1 && q.edits[0].c == 0);
		CHECK(ApplyAll(copy, q.edits));
		const std::vector<int> ticks = NodeTicks(copy);
		CHECK(ticks.size() == ticks_before.size() + 1);
		if (ticks.size() != ticks_before.size() + 1) continue;
		std::vector<int> rest = ticks; rest.erase(rest.begin() + q.select_node);
		for (size_t k = 1; k < rest.size(); ++k) CHECK(rest[k] >= ticks_before[k] && rest[k] <= ticks_before[k] + 2);     // ground() costs a tick; no ten ticks early
		++placed;
	}
	CHECK(placed > 8);
}

// Fix round 3 of Task 16: a gate, or a timer of the other kind, placed inside a waitMS wait gives up
// its ticks in milliseconds, so that every later node keeps its tick and the path is the same.
static void place_inside_a_millisecond_timer_keeps_the_timing()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(40)\r\nwaitMS(400)\r\nwaitMS(300)\r\nwaitPH(20)\r\n";
	CFakeModel m(text);
	SRig rig(&m);
	rig.Idle();
	const std::vector<int> ticks_before = NodeTicks(m);
	const std::vector<SSample> motion = MotionOf(m);
	const int elements[3] = { eElGate, eElTimerSteps, eElTimerMs };
	int placed = 0, in_ms = 0;
	for (int t = 43; t < 120; t += 5)
		for (int e = 0; e < 3; ++e)
		{
			CFakeModel copy(text);
			STickPlace q;
			CHECK(PlaceAtTickEdits(copy, rig.view, elements[e], t, q));
			if (q.edits[0].c == 3) ++in_ms;
			CHECK(ApplyAll(copy, q.edits));
			const std::vector<int> ticks = NodeTicks(copy);
			CHECK(ticks.size() == ticks_before.size() + 1);
			if (ticks.size() != ticks_before.size() + 1) continue;
			std::vector<int> rest = ticks; rest.erase(rest.begin() + q.select_node);
			CHECK(rest == ticks_before);
			CHECK(SameMotion(copy, motion));
			++placed;
		}
	CHECK(placed > 30 && in_ms > 10);
}

// Fix round 3 of Task 16: a waitMS after a jump's landing is no part of the jump (its wait after
// landing is a waitPH): a gate or a timer inside it splits it as in any waitMS wait.
static void place_in_a_millisecond_wait_after_landing_keeps_the_timing()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(10); +jump; airborne(); -jump; ground(); waitMS(80)\r\n"
		"+jump; airborne(); -jump; ground(); waitMS(60)\r\nwaitPH(20)\r\n";
	CFakeModel m(text);
	CHECK(!m.Document().read_only);
	SRig rig(&m);
	rig.Idle();
	const std::vector<int> ticks_before = NodeTicks(m);
	const std::vector<SSample> motion = MotionOf(m);
	std::vector<SNodeView> rows; BuildNodeViews(m, rows);
	int placed = 0;
	const int elements[3] = { eElGate, eElTimerSteps, eElTimerMs };
	for (size_t r = 0; r < rows.size(); ++r)
	{
		if (!rows[r].is_jump || rows[r].tick_landing < 0) continue;
		for (int t = rows[r].tick_landing + 1; t < rows[r].tick_landing + 8; ++t)
			for (int e = 0; e < 3; ++e)
			{
				CFakeModel copy(text);
				STickPlace q;
				CHECK(PlaceAtTickEdits(copy, rig.view, elements[e], t, q));
				CHECK(!q.into_wait && !q.into_jump && !q.after_jump);
				CHECK(ApplyAll(copy, q.edits));
				const std::vector<int> ticks = NodeTicks(copy);
				CHECK(ticks.size() == ticks_before.size() + 1);
				if (ticks.size() != ticks_before.size() + 1) continue;
				std::vector<int> rest = ticks; rest.erase(rest.begin() + q.select_node);
				CHECK(rest == ticks_before);
				CHECK(SameMotion(copy, motion));
				++placed;
			}
	}
	CHECK(placed > 30);
}

// Fix round 3 of Task 16: a gate that a placing split a wait for goes out again with the edits the
// shell sends for a delete (CostGivenBackEdits first): the text is the text before the placing, byte
// for byte, in a plain waitPH, in a waitMS and in a jump's wait after landing, on each tick of each.
static void taking_a_split_gate_out_gives_the_ticks_back()
{
	const std::string head =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\n";
	const std::string texts[3] = {
		head + "waitPH(50)\r\nwaitPH(40)\r\nwaitPH(30)\r\n",
		head + "waitPH(40)\r\nwaitMS(400)\r\nwaitMS(300)\r\nwaitPH(20)\r\n",
		head + "waitPH(10); +jump; airborne(); -jump; ground(); waitPH(6)\r\n+jump; airborne(); -jump; ground(); waitPH(5)\r\nwaitPH(20)\r\n" };
	int taken = 0;
	for (int c = 0; c < 3; ++c)
	{
		CFakeModel m(texts[c]);
		SRig rig(&m);
		rig.Idle();
		const std::vector<int> ticks_before = NodeTicks(m);
		const std::vector<SSample> motion = MotionOf(m);
		const int last = (int)m.SampleCount() > 160 ? 160 : (int)m.SampleCount() - 1;
		for (int t = 12; t < last; t += 3)
		{
			CFakeModel copy(texts[c]);
			STickPlace q;
			if (!PlaceAtTickEdits(copy, rig.view, eElGate, t, q) || !ApplyAll(copy, q.edits)) continue;
			if (WriteScript(copy.Document()) == texts[c]) continue;
			std::vector<SEdit> edits;
			CostGivenBackEdits(copy, std::vector<int>(1, q.select_node), edits);
			edits.push_back(MakeEdit(eEditDeleteNode, q.select_node));
			CHECK(ApplyAll(copy, edits));
			CHECK(WriteScript(copy.Document()) == texts[c]);
			CHECK(NodeTicks(copy) == ticks_before && SameMotion(copy, motion));
			CHECK(copy.Undo() && copy.Undo());
			++taken;
		}
	}
	CHECK(taken > 30);
}

// Task 18 of plan 2: a gate whose tick, or whose node before's, the run has not reached (the
// re-simulation its placing started, or a work range that ends before it) gives no ticks back and
// is not removed: CostGivenBackEdits says FALSE, with "stopped" when nothing simulates. On a complete
// path a gate that never resolved costs nothing and goes as it is.
struct CUnfinishedModel : public CFakeModel {
	size_t front; bool simulating;
	explicit CUnfinishedModel(const std::string& text) : CFakeModel(text), front(0), simulating(true) {}
	virtual size_t SimulatedTo() const { return front < CFakeModel::SampleCount() ? front : CFakeModel::SampleCount(); }
	virtual int TokenTick(int item) const { const int t = CFakeModel::TokenTick(item); return t >= (int)SimulatedTo() ? -1 : t; }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); if (simulating) out.status = eStatusSimulating; }
};

// Fix round 1 (E-M10): the session while a text waits for its run: SimulatedTo() is 0 and TokenTick
// answers the ticks of the text before (here the fake's own, none -1).
struct CTextWaitsModel : public CFakeModel {
	explicit CTextWaitsModel(const std::string& text) : CFakeModel(text) {}
	virtual size_t SimulatedTo() const { return 0; }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); out.status = eStatusSimulating; }
};
// A path that ends at `end` samples with nothing simulating: at the work range's end (horizon "limit",
// WorkEnd set), or, without the work range, at a stall; the waits after it read -1. With `cap` the
// horizon "limit" is the 30 minutes of script time, before a work range that ends later.
struct CCutModel : public CFakeModel {
	size_t end; bool work_range; bool cap;
	CCutModel(const std::string& text, size_t end_) : CFakeModel(text), end(end_), work_range(true), cap(false) {}
	virtual size_t SampleCount() const { return end < CFakeModel::SampleCount() ? end : CFakeModel::SampleCount(); }
	virtual size_t SimulatedTo() const { return SampleCount(); }
	virtual int TokenTick(int item) const { const int t = CFakeModel::TokenTick(item); return t >= (int)SampleCount() ? -1 : t; }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); out.status = eStatusPredictedTo; out.horizon = work_range ? eHorizonLimit : eHorizonStall; out.tick = (unsigned)end - 1; }
	virtual unsigned WorkEnd() const { return !work_range ? UINT_MAX : cap ? (unsigned)end + 100 : (unsigned)end - 1; }
};

static void taking_a_gate_out_waits_for_its_ticks()
{
	const std::string text =
		"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n[script_event]\r\n"
		"tas_strafebot 0; yaw(-44); +autosprint; +forward\r\nwaitPH(50)\r\nwaitPH(40)\r\nwaitPH(30)\r\n";
	CFakeModel full(text);
	SViewState view; DefaultViewState(view);
	STickPlace q;
	CHECK(PlaceAtTickEdits(full, view, eElGate, 30, q) && ApplyAll(full, q.edits));
	if (q.select_node < 0) return;
	std::vector<SNode> nodes; BuildNodes(full.Document(), nodes);
	const int gate_tick = full.TokenTick(nodes[q.select_node].wait_item);
	CHECK(gate_tick > 0);
	const std::string placed = WriteScript(full.Document());
	std::vector<SEdit> edits;
	bool stopped = true;
	CHECK(CostGivenBackEdits(full, std::vector<int>(1, q.select_node), edits, &stopped) && !edits.empty() && !stopped);     // the full path: the ticks go back
	// The run has not passed the gate yet: no gift, refused (pending).
	CUnfinishedModel m(placed);
	m.front = (size_t)gate_tick;
	edits.clear(); stopped = true;
	CHECK(!CostGivenBackEdits(m, std::vector<int>(1, q.select_node), edits, &stopped) && edits.empty() && !stopped);
	// Nothing simulates and the samples after the front are older ones (a work range): refused (stopped).
	m.simulating = false;
	CHECK(!CostGivenBackEdits(m, std::vector<int>(1, q.select_node), edits, &stopped) && edits.empty() && stopped);
	// Past the gate: the gift again.
	m.front = (size_t)gate_tick + 1; m.simulating = true;
	CHECK(CostGivenBackEdits(m, std::vector<int>(1, q.select_node), edits, &stopped) && !edits.empty());
	// A timer removed is a decision about time: nothing to wait for.
	m.front = 1; edits.clear();
	CHECK(CostGivenBackEdits(m, std::vector<int>(1, q.select_node + 1), edits) && edits.empty());
	// Fix round 1 (E-M10): a text waits for its run (SimulatedTo() is 0) and TokenTick answers the ticks of
	// the text before, none of them -1: the placing's test refuses both ticks (pending).
	CTextWaitsModel w(placed);
	edits.clear(); stopped = true;
	CHECK(!CostGivenBackEdits(w, std::vector<int>(1, q.select_node), edits, &stopped) && edits.empty() && !stopped);
	// Fix round 1 (concern 3): a path cut at the work range's end, nothing after it: the gate behind the
	// end was not simulated, refused (stopped); the same path ended by a stall (no work range) is complete,
	// and the gate that never resolved goes for nothing.
	CCutModel c(placed, (size_t)gate_tick - 2);
	edits.clear(); stopped = false;
	CHECK(!CostGivenBackEdits(c, std::vector<int>(1, q.select_node), edits, &stopped) && edits.empty() && stopped);
	c.work_range = false;
	CHECK(CostGivenBackEdits(c, std::vector<int>(1, q.select_node), edits, &stopped) && edits.empty());
	// Fix round 2: the horizon "limit" of the 30 minutes of script time with a work range that ends later
	// is not the work range's end: the path is complete, the gate behind it goes for nothing.
	c.work_range = true; c.cap = true; stopped = true;
	CHECK(CostGivenBackEdits(c, std::vector<int>(1, q.select_node), edits, &stopped) && edits.empty() && !stopped);
}

// Thinning keeps the wall marks: 20 wall ticks in 180 000 samples seen from far above are red.
static void thinned_trail_keeps_wall_ticks()
{
	CSyntheticPath m;
	m.Line(180000, 0, 0.05f);
	for (int k = 0; k < 20; ++k) m.samples[90000 + k * 37].contact = kSampleContactWall;
	SRig rig(&m);
	rig.frame = MakeFrame(V(1, 9000, 4500), V(0, 0, 4500));
	rig.Idle();
	CHECK(rig.list.CountColor(false, kError) > 0);
}

// The flow dashes move by the speed at the playhead times each frame's time only.
static void flow_phase_adds_speed_times_time()
{
	CFakeModel m;
	SRig rig(&m);
	m.Play(1.f);
	m.Seek(100); m.Play(1.f);
	rig.Idle();
	const float p0 = world_detail::Storage().flow_phase;
	const float v1 = sqrtf(m.Sample(100).vel[0] * m.Sample(100).vel[0] + m.Sample(100).vel[2] * m.Sample(100).vel[2]);
	rig.Idle();                                                              // 0.05 s at v1
	const float p1 = world_detail::Storage().flow_phase;
	CHECK(close_to(p1 - p0, v1 * 0.05f, 1e-3f));
	m.Seek(5); m.Play(1.f);
	const float v2 = sqrtf(m.Sample(5).vel[0] * m.Sample(5).vel[0] + m.Sample(5).vel[2] * m.Sample(5).vel[2]);
	CHECK(fabsf(v2 - v1) > 0.5f);
	rig.Idle();
	CHECK(close_to(world_detail::Storage().flow_phase - p1, v2 * 0.05f, 1e-3f));   // no jump by time times the change
}

// The ruler: armed from the palette, two clicks on the ground, the length drawn at the middle; a
// change of the armed tile clears it.
static void ruler_measures_two_points()
{
	CFakeModel m;
	SRig rig(&m);
	rig.view.snap = eSnapGround;
	rig.view.armed_element = eElRuler;
	rig.Idle();
	const float ax = 800, ay = 600, bx = 1100, by = 600;
	const SVec ga = rig.GroundUnder(ax, ay), gb = rig.GroundUnder(bx, by);
	const int nodes_before = NodeCount(m.Document());
	rig.Click(ax, ay);
	CHECK(rig.view.ruler_on && rig.view.ruler_points == 1);
	rig.Click(bx, by);
	CHECK(rig.view.ruler_points == 2 && rig.view.armed_element == eElRuler);
	CHECK(NodeCount(m.Document()) == nodes_before);                          // no edit
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle(5, 5);
	char want[32]; snprintf(want, sizeof(want), "%.3f m", Length(Sub(gb, ga)));
	CHECK(FindText(log, want) != 0);
	rig.ctx.Draw().SetLog(0);
	rig.view.armed_element = eElGate;
	rig.Idle(5, 5);
	CHECK(!rig.view.ruler_on && rig.view.ruler_points == 0);
}

// ---------------------------------------------------------------------------------------------
// Fix round 2
// ---------------------------------------------------------------------------------------------
// The work of a frame does not grow with the path: with 180 000 samples no frame after the first
// (which builds the path's index) reads more than 40 000 of them, for a camera that sees the whole
// path, one inside it, one that moved since the frame before, with the pointer on the trail and with
// a tile armed; a second frame with nothing changed reuses every buffer of the trail.
static void frame_cost_independent_of_path_length()
{
	CSyntheticPath m;
	m.Line(180000, 0, 0.05f);                                            // 9 km along +z
	SRig rig(&m);
	rig.frame = MakeFrame(V(1, 9000, 4500), V(0, 0, 4500));
	rig.Idle();                                                          // builds the index
	struct SView { SVec eye, target; } views[] = {
		{ V(1, 9000, 4500), V(0, 0, 4500) },                             // the whole path
		{ V(0.5f, 1.6f, 4500), V(0.5f, 1.0f, 4600) },                    // inside it, looking along it
		{ V(0.5f, 3.0f, 4000), V(0.f, 0.f, 4100) },                      // moved
		{ V(3.0f, 6.0f, 4300), V(0.f, 0.f, 4330) },                      // moved again
	};
	size_t worst = 0;
	for (size_t k = 0; k < sizeof(views) / sizeof(views[0]); ++k)
	{
		rig.frame = MakeFrame(views[k].eye, views[k].target);
		float x = 960, y = 700;
		rig.ToScreen(PosOf(m.samples[k == 0 ? 90000 : 86000 + 1000 * k]), x, y);
		for (int armed = 0; armed < 2; ++armed)
		{
			rig.view.armed_element = armed ? eElGate : -1;
			m.samples_read = 0;
			rig.Idle(x, y);
			if (m.samples_read > worst) worst = m.samples_read;
			CHECK(m.samples_read <= 40000);
			CHECK(WorldState().trail_vertices > 0);
		}
	}
	printf("  most samples read in a frame: %u\n", (unsigned)worst);
	// Nothing changed: the second frame reuses the buffers of the first.
	rig.view.armed_element = -1;
	rig.frame = MakeFrame(views[1].eye, views[1].target);
	rig.Idle(960, 700);
	rig.Idle(960, 700);
	const SWorldState& s = WorldState();
	const void* data[3] = { s.trail_points[0].data(), s.trail_kept.data(), rig.list.Tris(false).data() };
	const size_t capacity[3] = { s.trail_points[0].capacity(), s.trail_kept.capacity(), rig.list.Tris(false).capacity() };
	m.samples_read = 0;
	rig.Idle(960, 700);
	CHECK(s.trail_points[0].data() == data[0] && s.trail_kept.data() == data[1] && rig.list.Tris(false).data() == data[2]);
	CHECK(s.trail_points[0].capacity() == capacity[0] && s.trail_kept.capacity() == capacity[1] && rig.list.Tris(false).capacity() == capacity[2]);
	CHECK(m.samples_read <= 40000);
}

// A script whose actor stands still: every row is reached on one spot (the origin).
static std::string StandingScript(int waits)
{
	std::string text = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\n\r\n[script_event]\r\n";
	for (int k = 0; k < waits; ++k) text += "waitPH(3)\r\n";
	return text;
}

static float DiscDistance(const SWorldState& s, size_t k) { const float dx = s.disc_xy[k * 2] - s.disc_anchor[k * 2], dy = s.disc_xy[k * 2 + 1] - s.disc_anchor[k * 2 + 1]; return sqrtf(dx * dx + dy * dy); }

// Ten rows on one spot seen from far above are one disc with their count, on the spot; a click on
// it selects the first row of the group and asks the camera to focus the group.
static void ten_rows_on_one_spot_are_one_disc()
{
	CFakeModel m(StandingScript(9));
	SRig rig(&m);
	CHECK(rig.nodes.size() == 10);
	rig.frame = MakeFrame(V(0.01f, 300, 0), V(0, 0, 0));
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	const SWorldState& s = WorldState();
	CHECK(s.disc_nodes.size() == 1);
	if (s.disc_nodes.size() != 1) return;
	CHECK(s.disc_count[0] == 10 && s.disc_nodes[0] == rig.nodes[0].node);
	CHECK(DiscDistance(s, 0) <= 0.5f);
	CHECK(FindText(log, "10") != 0);
	const float x = s.disc_xy[0], y = s.disc_xy[1];
	rig.Click(x, y);
	CHECK(rig.view.selected_nodes.size() == 1 && rig.view.selected_nodes[0] == rig.nodes[0].node);
	CHECK(rig.result.focus);
	CHECK(fabsf(rig.result.focus_center[0]) < 0.01f && fabsf(rig.result.focus_center[2]) < 0.01f && rig.result.focus_radius > 0);
	rig.Idle();
	CHECK(!rig.result.focus);
	// The demo route from 1200 m up (the review's case): no disc stands more than three disc
	// diameters from its sample.
	CFakeModel demo;
	SRig far(&demo);
	far.frame = MakeFrame(V(-10, 1200, -17), V(-10, 0, 0));
	far.Idle();
	const SWorldState& t = WorldState();
	CHECK(!t.disc_nodes.empty());
	for (size_t k = 0; k < t.disc_nodes.size(); ++k) CHECK(DiscDistance(t, k) <= 3 * 2 * kWorldDiscR + 0.5f);
}

// Three rows on one spot stand side by side, none covering another, each within three diameters of
// its sample, the displaced ones with a leader line to it.
static void three_rows_on_one_spot_side_by_side()
{
	CFakeModel m(StandingScript(2));
	SRig rig(&m);
	CHECK(rig.nodes.size() == 3);
	rig.frame = MakeFrame(V(0.01f, 30, 0), V(0, 0, 0));
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	const SWorldState& s = WorldState();
	CHECK(s.disc_nodes.size() == 3);
	if (s.disc_nodes.size() != 3) return;
	for (size_t k = 0; k < 3; ++k)
	{
		CHECK(s.disc_count[k] == 1);
		CHECK(DiscDistance(s, k) <= 3 * 2 * kWorldDiscR);
		for (size_t j = 0; j < k; ++j)
		{
			const float dx = s.disc_xy[k * 2] - s.disc_xy[j * 2], dy = s.disc_xy[k * 2 + 1] - s.disc_xy[j * 2 + 1];
			CHECK(sqrtf(dx * dx + dy * dy) >= 2 * kWorldDiscR);
		}
	}
	CHECK(CountFillsMeeting(log, kWorldDiscLeader, MakeRect(0, 0, kW, kH)) >= 2);
	const char* numbers[3] = { "1", "2", "3" };
	for (int k = 0; k < 3; ++k)
	{
		const STextRun* t = FindText(log, numbers[k]);
		CHECK(t != 0);
		if (t) CHECK(fabsf((t->ink.x0 + t->ink.x1) * 0.5f - s.disc_xy[k * 2]) < kWorldDiscR);    // each number in its disc
	}
}

// The gate's move handle stands clear of its row's disc: a press at the handle's drawn position
// moves the gate, a press on the disc does not (it selects).
static void gate_move_handle_clear_of_disc()
{
	CFakeModel m;
	m.Seek(412);
	SRig rig(&m);
	const int row = YawGateRow(rig);                                       // the gate of the gizmo page, as its camera sees it
	CHECK(row >= 0);
	if (row < 0) return;
	const int gate = rig.nodes[row].node;
	rig.view.selected_nodes.push_back(gate);
	rig.view.snap = eSnapOff;
	rig.frame = MakeFrame(V(-10, 6.5f, 8), V(-17.5f, 0.3f, 18.5f));
	rig.Idle();
	const SWorldState& s = WorldState();
	const SWorldHandles& h = s.handles;
	CHECK(h.gate);
	int at = -1;
	for (size_t i = 0; i < s.disc_nodes.size(); ++i) if (s.disc_nodes[i] == gate) at = (int)i;
	CHECK(at >= 0);
	if (!h.gate || at < 0) return;
	for (size_t i = 0; i < s.disc_nodes.size(); ++i)                       // clear of every disc
	{
		const float dx = h.move[0] - s.disc_xy[i * 2], dy = h.move[1] - s.disc_xy[i * 2 + 1];
		CHECK(sqrtf(dx * dx + dy * dy) >= kWorldDiscR + kWorldHandlePx * 0.5f);
	}
	const float dx0 = s.disc_xy[at * 2], dy0 = s.disc_xy[at * 2 + 1];
	// A press on the disc and a drag: the gate stays; a click on the disc selects its row.
	const std::string before = WriteScript(m.Document());
	rig.DragTo(dx0, dy0, dx0 + 80, dy0 + 40);
	CHECK(WriteScript(m.Document()) == before);
	rig.view.selected_nodes.assign(1, 0);
	rig.Idle();
	rig.Click(dx0, dy0);
	CHECK(rig.view.selected_nodes.size() == 1 && rig.view.selected_nodes[0] == gate);
	// A press on the handle where it is drawn moves the gate.
	rig.Idle();
	const tasg::SZone z0 = ZoneOfNode(m.Document(), gate);
	rig.DragTo(h.move[0], h.move[1], h.move[0] + 80, h.move[1] + 40);
	const tasg::SZone& z1 = ZoneOfNode(m.Document(), gate);
	CHECK(fabsf(z1.center.x - z0.center.x) + fabsf(z1.center.z - z0.center.z) > 0.5f);
	CHECK(m.Undo());
}

// Close to the path, where consecutive samples are more than kWorldTickDotPx apart on the screen,
// every sample gets a dot; from far away none does.
static void tick_dots_when_close()
{
	CSyntheticPath m;
	m.Line(400, 0, 0.5f);                                                // 200 m along +z, a sample every 0.5 m
	SRig rig(&m);
	rig.frame = MakeFrame(V(1, 3, -2), V(0, 0, 12));
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	const SWorldState& s = WorldState();
	CHECK(s.trail_dots > 10 && s.trail_dots < 400);
	CHECK(CountFillsMeeting(log, kWorldTickDotRim, MakeRect(0, 0, kW, kH)) == (int)s.trail_dots);
	// Each dot is on a sample: the first samples ahead of the camera are dotted.
	float x, y;
	CHECK(rig.ToScreen(PosOf(m.samples[10]), x, y));
	CHECK(CountFillsMeeting(log, kWorldTickDotRim, MakeRect(x - 1, y - 1, 2, 2)) >= 1);
	rig.frame = MakeFrame(V(1, 3000, 100), V(0, 0, 100));
	rig.Idle();
	CHECK(s.trail_dots == 0);
}

// The trail as drawn: the speed colour in the depth-tested pass, the same at kWorldSeeThrough in the
// see-through pass, both over the path's extent; the halo; the bot line on steered ticks; amber from
// the first unvouched tick on.
static void trail_colours_and_passes()
{
	CSyntheticPath m(StandingScript(1));
	m.changers = false;                                                  // nothing but the trail
	m.Line(2000, 0, 0.07f);                                              // 140 m along +z at 7 m/s
	for (int k = 500; k < 700; ++k) m.samples[k].flags = kSampleFlagBotSteers;
	SRig rig(&m);
	rig.frame = MakeFrame(V(30, 150, 70), V(0, 0, 70));
	rig.Idle();
	const Color c = SpeedColor(7);
	CHECK(rig.list.CountColor(false, c) > 0);
	CHECK(rig.list.CountColor(true, WithAlpha(c, kWorldSeeThrough)) > 0);
	CHECK(rig.list.CountColor(false, WithAlpha(c, kWorldHaloAlpha)) > 0);
	CHECK(rig.list.CountColor(false, kWorldBot) > 0);
	CHECK(rig.list.CountColor(false, kWarning) == 0);
	SVec lo, hi;
	CHECK(rig.list.PassBounds(true, lo, hi));
	CHECK(lo.z < 1 && hi.z > 139 && fabsf(lo.x) < 0.5f && fabsf(hi.x) < 0.5f);
	m.unvouched_from = 1000;
	rig.Idle();
	CHECK(rig.list.CountColor(false, kWarning) > 0);
	SVec wlo = V(0, 0, 0), whi = V(0, 0, 0); bool any = false;                                   // amber only from tick 1000 on (z >= 70 m)
	for (size_t i = 0; i < rig.list.Tris(false).size(); ++i)
	{
		const SWorldVertex& v = rig.list.Tris(false)[i];
		if (v.color != kWarning) continue;
		if (!any) { wlo = whi = V(v.x, v.y, v.z); any = true; }
		wlo.z = v.z < wlo.z ? v.z : wlo.z; whi.z = v.z > whi.z ? v.z : whi.z;
	}
	CHECK(any && wlo.z > 69.f && whi.z > 139.f);
}

// Discs carry their row numbers, the jump its pill with length and top speed.
static void discs_numbers_and_jump_pill()
{
	CFakeModel m;
	SRig rig(&m);
	rig.frame = MakeFrame(V(-10, 40, -10), V(-10, 0, 30));
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	const SWorldState& s = WorldState();
	CHECK(!s.disc_nodes.empty());
	for (size_t k = 0; k < s.disc_nodes.size(); ++k)
	{
		if (s.disc_count[k] != 1) continue;
		char number[16]; snprintf(number, sizeof(number), "%d", rig.RowOfNode(s.disc_nodes[k]) + 1);
		const SRect disc = MakeRect(s.disc_xy[k * 2] - kWorldDiscR * 2, s.disc_xy[k * 2 + 1] - kWorldDiscR, kWorldDiscR * 4, kWorldDiscR * 2);
		CHECK(FindTextIn(log, number, disc) != 0);
	}
	int jump = -1;
	for (size_t i = 0; i < rig.nodes.size() && jump < 0; ++i) if (rig.nodes[i].is_jump && rig.nodes[i].reached && rig.nodes[i].tick_landing > rig.nodes[i].tick) jump = (int)i;
	CHECK(jump >= 0);
	if (jump < 0) return;
	const SNodeView& v = rig.nodes[jump];
	const SSample& a = m.Sample((size_t)v.tick); const SSample& b = m.Sample((size_t)v.tick_landing);
	float peak = 0;
	for (int t = v.tick; t <= v.tick_landing; ++t) { const SSample& q = m.Sample((size_t)t); const float h = sqrtf(q.vel[0] * q.vel[0] + q.vel[2] * q.vel[2]); if (h > peak) peak = h; }
	char want[96];
	snprintf(want, sizeof(want), "jump %.3f m \xB7 %.3f m/s", sqrtf((b.pos[0] - a.pos[0]) * (b.pos[0] - a.pos[0]) + (b.pos[2] - a.pos[2]) * (b.pos[2] - a.pos[2])), peak);
	const STextRun* pill = FindText(log, want);
	CHECK(pill != 0);
	if (pill) CHECK(TextUnclipped(*pill));
}

// The pill of the next jump at or after the playhead is drawn as it was; the other pills step back
// to kWorldPillOtherAlpha. A selected jump row's pill leads instead.
static void next_jump_pill_leads()
{
	CFakeModel m;
	SRig rig(&m);
	rig.frame = MakeFrame(V(-10, 40, -10), V(-10, 0, 30));
	std::vector<int> jumps;
	for (size_t i = 0; i < rig.nodes.size(); ++i) if (rig.nodes[i].is_jump && rig.nodes[i].reached && rig.nodes[i].tick_landing > rig.nodes[i].tick) jumps.push_back((int)i);
	CHECK(jumps.size() >= 2);
	if (jumps.size() < 2) return;
	const Color faded = WithAlpha(kText, kWorldPillOtherAlpha);
	for (int pass = 0; pass < 2; ++pass)
	{
		// pass 0: the playhead just after the first jump's landing, so the second jump comes next;
		// pass 1: the playhead at 0 (the first jump next) and the second jump's row selected.
		m.Seek(pass ? 0 : (unsigned)rig.nodes[jumps[0]].tick_landing + 1);
		rig.view.selected_nodes.clear();
		if (pass) rig.view.selected_nodes.push_back(rig.nodes[jumps[1]].node);
		SDrawLog log; rig.ctx.Draw().SetLog(&log);
		rig.Idle();
		rig.ctx.Draw().SetLog(0);
		int full = 0, stepped_back = 0;
		const STextRun* lead = 0;
		for (size_t i = 0; i < log.texts.size(); ++i)
		{
			const STextRun& t = log.texts[i];
			if (t.text.compare(0, 5, "jump ") != 0) continue;
			if (t.color == kText) { ++full; lead = &t; }
			else if (t.color == faded) ++stepped_back;
		}
		CHECK(full == 1 && stepped_back >= 1);
		// Only the ink steps back: every pill keeps its solid fill, so nothing shows through it.
		int faded_fills = 0;
		for (size_t i = 0; i < log.fills.size(); ++i) if (log.fills[i].color == WithAlpha(kOnAccent, kWorldPillAlpha * kWorldPillOtherAlpha)) ++faded_fills;
		CHECK(faded_fills == 0);
		const SWorldJumpPill& want = WorldState().jump_pills[jumps[1]];
		CHECK(lead != 0 && lead->text == want.text);                                  // the second jump's pill leads
		if (g_test_fail) printf("  pass %d: %d full, %d stepped back\n", pass, full, stepped_back);
	}
}

// A selected gate near the right edge of the world rectangle: its badges, pushed away from the
// disc past the gizmo's handles, stay inside the world rectangle, and badges moved farther than one
// disc radius from their place get a one-pixel leader line to their disc.
static void pushed_badges_stay_inside_with_a_leader()
{
	CFakeModel m;
	m.Seek(412);
	SRig rig(&m);
	const int row = YawGateRow(rig);
	CHECK(row >= 0);
	if (row < 0) return;
	rig.view.selected_nodes.assign(1, rig.nodes[row].node);
	int views = 0, cut = 0, leaders = 0, pushed_far = 0;
	for (int k = 0; k < 240; ++k)
	{
		const float a = k * 0.0731f * 6.2832f, r = 3.f + (k % 7) * 1.5f;
		const SVec target = V(-17.5f, 0.3f, 18.5f);
		rig.frame = MakeFrame(V(target.x + r * cosf(a), 1.5f + (k % 5) * 1.5f, target.z + r * sinf(a)), target);
		rig.Idle();
		const SWorldState& s0 = WorldState();
		int disc = -1;
		for (size_t d = 0; d < s0.disc_nodes.size(); ++d) if (s0.disc_nodes[d] == rig.nodes[row].node && s0.disc_count[d] == 1) disc = (int)d;
		if (disc < 0 || !s0.handles.gate) continue;
		const float dx = s0.disc_xy[disc * 2], dy = s0.disc_xy[disc * 2 + 1];
		if (dx < 60 || dx > kW - 200 || dy < 40 || dy > kH - 40) continue;
		const world_detail::SCam cam(rig.frame, 1);
		const float badges_w = world_detail::BadgesWidth(rig.ctx.Draw(), cam, world_detail::Facts(m, rig.nodes[row].node).badges);
		if (badges_w > 0)
		{
			// In the whole world: a leader exists exactly when the badges stand farther than one disc
			// radius from their disc, and no badge covers a handle of the gizmo.
			rig.Idle();
			rig.Idle();
			SDrawLog log; rig.ctx.Draw().SetLog(&log);
			rig.Idle();
			rig.ctx.Draw().SetLog(0);
			const SWorldState& s = WorldState();
			for (size_t d = 0; d < s.disc_nodes.size(); ++d) if (s.disc_nodes[d] == rig.nodes[row].node && s.disc_count[d] == 1) disc = (int)d;
			const float x = s.disc_xy[disc * 2], y = s.disc_xy[disc * 2 + 1];
			const float left = Snap(s.badge_x[disc] + kWorldBadgeDx), bh = Snap(kWorldBadgeH);
			const float by = Snap(y - bh * 0.5f + (s.badge_line[disc] - (s.badge_lines[disc] - 1) * 0.5f) * (bh + Snap(kWorldBadgeGap))), mid = Snap(by + bh * 0.5f) + 0.5f;
			const bool pushed = s.badge_push_node == rig.nodes[row].node && s.badge_push_dx > kWorldDiscR;
			if (pushed) ++pushed_far;
			bool leader = false;
			for (size_t i = 0; i < log.fills.size(); ++i)
			{
				// The one-pixel line at the badges' middle from the disc to the first badge.
				const SFillRun& f = log.fills[i];
				if (f.color == kWorldDiscLeader && f.bounds.y1 - f.bounds.y0 <= 3 && f.bounds.y0 <= mid + 1 && f.bounds.y1 >= mid - 1 && f.bounds.x0 >= x && f.bounds.x0 <= x + kWorldDiscSelR + 1 && fabsf(f.bounds.x1 - left) <= 1.5f) leader = true;
			}
			if (leader) ++leaders;
			CHECK(leader == pushed);
			if (leader != pushed) printf("  ... view %d: pushed %g, leader %d\n", k, s.badge_push_dx, (int)leader);
			const float half = kWorldHandlePx * 0.5f + kWorldHandleLine;
			const SRect band = MakeRect(left, by, badges_w, bh);
			float pts[7][2];
			for (int h = 0; h < 4; ++h) { pts[h][0] = s.handles.face[h][0]; pts[h][1] = s.handles.face[h][1]; }
			pts[4][0] = s.handles.lift[0]; pts[4][1] = s.handles.lift[1]; pts[5][0] = s.handles.turn[0]; pts[5][1] = s.handles.turn[1]; pts[6][0] = s.handles.move[0]; pts[6][1] = s.handles.move[1];
			for (int h = 0; h < 7 && s.handles.gate; ++h)
			{
				const bool meets = BoxesMeet(MakeRect(pts[h][0] - half, pts[h][1] - half, half * 2, half * 2), band);
				CHECK(!meets);
				if (meets) printf("  ... view %d: handle %d at %g, %g under the badges %g..%g, %g..%g (base %d at %g, %g)\n", k, h, pts[h][0], pts[h][1], band.x0, band.x1, band.y0, band.y1, s.gizmo_base_node, s.gizmo_base[0], s.gizmo_base[1]);
			}
		}
		// The world ends a little right of the disc: the badges stay inside it.
		rig.frame.world_rect = MakeRect(0, 0, dx + kWorldDiscSelR + 40, kH);
		rig.Idle();
		rig.Idle();
		const SWorldState& s = WorldState();
		disc = -1;
		for (size_t d = 0; d < s.disc_nodes.size(); ++d) if (s.disc_nodes[d] == rig.nodes[row].node && s.disc_count[d] == 1) disc = (int)d;
		if (disc < 0) continue;
		++views;
		// The fills are cut to the world's clip: the badges' extent comes from the layout.
		if (s.badge_x[disc] + kWorldBadgeDx + badges_w > rig.frame.world_rect.x1 + 0.5f) ++cut;
	}
	printf("  %d views, %d pushed far, %d with a leader, %d badge boxes past the world's edge\n", views, pushed_far, leaders, cut);
	CHECK(views > 10);
	CHECK(cut == 0);
	CHECK(pushed_far > 0 && leaders == pushed_far);
}

// Gates by state: waiting (the playhead before it), resolved, missed (never reached), the start zone.
static void gate_state_colours()
{
	CFakeModel m("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\n\r\n[script_event]\r\n"
	             "+forward\r\nzone(0, 1, 5 | 1, 1, 0.3, 0, 0)\r\nzone(50, 1, 50 | 1, 1, 0.3, 0, 0)\r\n");
	SRig rig(&m);
	CHECK(rig.nodes.size() == 3 && rig.nodes[1].reached && !rig.nodes[2].reached);
	rig.frame = MakeFrame(V(10, 30, -10), V(20, 0, 25));
	const Color waiting = WithAlpha(kAccent, kWorldGateWaitAlpha);
	m.Seek(0);
	rig.Idle();
	CHECK(rig.list.CountColor(false, waiting) > 0);
	CHECK(rig.list.CountColor(false, kAccent) == 0);
	CHECK(rig.list.CountColor(false, kError) > 0);                     // missed
	CHECK(rig.list.CountColor(false, kStart) > 0);                     // the start zone
	m.Seek((unsigned)m.SampleCount() - 1);
	rig.Idle();
	CHECK(rig.list.CountColor(false, waiting) == 0);
	CHECK(rig.list.CountColor(false, kAccent) > 0);                    // resolved
}

// The hover ghost's tooltip: tick and time, speed and height above the ground.
static void ghost_tooltip_texts()
{
	CFakeModel m;
	SRig rig(&m);
	float x, y;
	CHECK(rig.ToScreen(PosOf(m.Sample(200)), x, y));
	SDrawLog log; rig.ctx.Overlay().SetLog(&log);
	rig.Idle(x, y);
	rig.ctx.Overlay().SetLog(0);
	const int t = rig.result.hover_tick;
	CHECK(t >= 198 && t <= 202);
	char want0[64], want1[96];
	snprintf(want0, sizeof(want0), "tick %d \xB7 %.3f s", t, t * 10 / 1000.f);
	const SSample& smp = m.Sample((size_t)t);
	snprintf(want1, sizeof(want1), "%.3f m/s \xB7 %.3f m above ground", sqrtf(smp.vel[0] * smp.vel[0] + smp.vel[2] * smp.vel[2]), smp.pos[1]);
	const STextRun* t0 = FindText(log, want0);
	CHECK(t0 != 0);
	CHECK(FindText(log, want1) != 0);
	// The box sits below the cursor picture: its top is one gap under the tip plus its own height, as TipBox places it.
	const world_detail::SCam cam(rig.frame, 1);
	const float pad_y = Snap(cam.Px(kWorldTipPadY)), gap = Snap(cam.Px(kWorldTipGap)), box_h = Snap(rig.ctx.Overlay().LineHeight(eFontSmall) * 2 + 2 * pad_y);
	if (t0) CHECK(fabsf(t0->y - (Snap(y + gap) + box_h + pad_y)) < 0.01f);
}

// The level changer's label: its destination and the finish time, above the box (not across it).
static void level_changer_label_above_its_box()
{
	CFakeModel m;
	SRig rig(&m);
	SLevelChangerView lc; m.LevelChanger(0, lc);
	const SLevelChangerShape& sh = lc.shapes[0];
	const SVec c = V(sh.center[0], sh.center[1], sh.center[2]);
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	for (int view = 0; view < 2; ++view)
	{
		rig.frame = view == 0 ? MakeFrame(V(c.x - 2, 6, c.z - 14), c) : MakeFrame(V(c.x + 0.01f, 25, c.z), c);   // from the side, from above
		log.texts.clear(); log.fills.clear();
		rig.Idle();
		const STextRun* to = FindText(log, ("to " + lc.destination).c_str());
		CHECK(to != 0);
		if (!to) continue;
		float top = 1e9f;
		for (int k = 0; k < 8; ++k)
		{
			const SVec p = V(c.x + ((k & 1) ? 1 : -1) * sh.axis_x[0], c.y + ((k & 2) ? 1 : -1) * sh.axis_y[1], c.z + ((k & 4) ? 1 : -1) * sh.axis_z[2]);
			float x, y; if (rig.ToScreen(p, x, y) && y < top) top = y;
		}
		CHECK(to->ink.y1 <= top);
	}
	rig.ctx.Draw().SetLog(0);
	CHECK(FindTextContaining(log, "finish ") == 0);                     // "finish" is the program's end (Time to end), never the changer's
}

// G2-I2 (Task 20 of plan 2): the time above a level changer is the statistics' (the tile "Level
// changer"): the first tick whose sample carries the changer's notice, "about" while it is predicted,
// the live run's tick without "about" while the verification refers to the script. Here the notice
// (the frozen world's sphere touches the changer) comes 20 samples before the first sample whose feet
// lie inside the box.
static void level_changer_label_is_the_statistics_time()
{
	CSyntheticPath m;
	SLevelChangerView lc; m.LevelChanger(0, lc);
	const SLevelChangerShape& sh = lc.shapes[0];
	const SVec c = V(sh.center[0], sh.center[1], sh.center[2]);
	m.samples.clear(); ++m.changes;
	int inside = -1;
	for (size_t i = 0; i < 300; ++i)
	{
		SSample s;
		memset(&s, 0, sizeof(s));
		s.tick = i; s.steps = i; s.time_ms = (unsigned)(i * 10);
		s.pos[0] = c.x; s.pos[1] = 0; s.pos[2] = c.z - 10 + 0.05f * i;     // along +z into the box
		s.vel[2] = 5;
		if (inside < 0 && fabsf(s.pos[2] - c.z) <= sh.axis_z[2]) inside = (int)i;
		m.samples.push_back(s);
	}
	CHECK(inside > 40);
	const int notice = inside - 20;
	for (size_t i = (size_t)notice; i < m.samples.size(); ++i) m.samples[i].notices |= kNoticeLevelChanger;
	SRig rig(&m);
	rig.frame = MakeFrame(V(c.x - 2, 6, c.z - 14), c);
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	char want[64];
	snprintf(want, sizeof(want), "reached about %.2f s", notice * 0.01f);
	CHECK(FindText(log, want) != 0);
	CHECK(FindTextContaining(log, "finish") == 0);
	// A live run of the script being edited met the changer 5 ticks earlier and ended there, as in the game:
	// its samples carry no changer notice, the status names the tick (fix round 1): its tick, without "about".
	m.Verify();
	m.live.assign(m.samples.begin(), m.samples.begin() + (notice - 5) + 1);
	for (size_t i = 0; i < m.live.size(); ++i) m.live[i].notices = 0;
	m.live_count = m.live.size();
	m.live_changer = notice - 5;
	log.texts.clear(); log.fills.clear();
	rig.Idle();
	snprintf(want, sizeof(want), "reached %.2f s", (notice - 5) * 0.01f);
	CHECK(FindText(log, want) != 0);
	// An edit takes the verification back: the predicted contact again, with "about".
	m.not_verified = true;
	log.texts.clear(); log.fills.clear();
	rig.Idle();
	snprintf(want, sizeof(want), "reached about %.2f s", notice * 0.01f);
	CHECK(FindText(log, want) != 0);
	rig.ctx.Draw().SetLog(0);
}

// A level changer's box shape: centre and three half axes, as CCF_Shape::ContactSphere places it.
static SLevelChangerShape ChangerTestBox(const SVec& c, const SVec& ax, const SVec& ay, const SVec& az)
{
	SLevelChangerShape sh;
	sh.sphere = false; sh.radius = 0.f;
	const SVec* in[4] = { &c, &ax, &ay, &az };
	float* out[4] = { sh.center, sh.axis_x, sh.axis_y, sh.axis_z };
	for (int i = 0; i < 4; ++i) { out[i][0] = in[i]->x; out[i][1] = in[i]->y; out[i][2] = in[i]->z; }
	return sh;
}

// A level changer's sphere shape: centre and radius, the axes the radius along the world axes.
static SLevelChangerShape ChangerTestSphere(const SVec& c, float r)
{
	SLevelChangerShape sh = ChangerTestBox(c, V(r, 0, 0), V(0, r, 0), V(0, 0, r));
	sh.sphere = true; sh.radius = r;
	return sh;
}

static SLevelChangerView ChangerTestView(const char* name, const char* destination)
{
	SLevelChangerView v; v.name = name; v.destination = destination;
	return v;
}

// The changer of l07_military's kind (exit_to_bar_01): a wall and two slabs turned in its local space.
// Every shape is drawn as the oriented box the game tests, at exactly its centre and half axes: every
// vertex of the changers' filled faces is a corner of one of the three boxes and each box has all
// eight corners, so nothing is drawn as the box along the world axes around them.
static void level_changer_boxes_drawn_as_the_game_tests_them()
{
	CFakeModel m;
	const float a = 30 * 3.14159265f / 180, b = 20 * 3.14159265f / 180;
	SLevelChangerView lc = ChangerTestView("exit_to_bar_01", "l05_bar");
	lc.shapes.push_back(ChangerTestBox(V(20, 5, 60), V(1.2f, 0, 0), V(0, 5, 0), V(0, 0, 6)));
	lc.shapes.push_back(ChangerTestBox(V(28, 3, 64), V(3 * cosf(a), 0, -3 * sinf(a)), V(0, 2, 0), V(1.5f * sinf(a), 0, 1.5f * cosf(a))));
	lc.shapes.push_back(ChangerTestBox(V(14, 2, 70), V(2.5f, 0, 0), V(0, 1.5f * cosf(b), 1.5f * sinf(b)), V(0, -4 * sinf(b), 4 * cosf(b))));
	m.changer_views.push_back(lc);
	SRig rig(&m);
	rig.frame = MakeFrame(V(-30, 60, 0), V(20, 3, 64));
	rig.Idle();
	const ui::Color face = WithAlpha(kWorldChanger, kWorldChangerFace);
	SBox boxes[3]; SVec corners[3][8];
	for (int i = 0; i < 3; ++i)
	{
		const SLevelChangerShape& sh = lc.shapes[i];
		boxes[i].center = V(sh.center[0], sh.center[1], sh.center[2]);
		boxes[i].half_axis[0] = V(sh.axis_x[0], sh.axis_x[1], sh.axis_x[2]);
		boxes[i].half_axis[1] = V(sh.axis_y[0], sh.axis_y[1], sh.axis_y[2]);
		boxes[i].half_axis[2] = V(sh.axis_z[0], sh.axis_z[1], sh.axis_z[2]);
		world_detail::Corners(boxes[i], corners[i]);
	}
	bool seen[3][8] = {};
	size_t vertices = 0, strays = 0;
	const std::vector<SWorldVertex>& tris = rig.list.Tris(false);
	for (size_t v = 0; v < tris.size(); ++v)
	{
		if (tris[v].color != face) continue;
		++vertices;
		bool matched = false;
		for (int i = 0; i < 3; ++i)
			for (int k = 0; k < 8; ++k)
				if (fabsf(tris[v].x - corners[i][k].x) < 1e-3f && fabsf(tris[v].y - corners[i][k].y) < 1e-3f && fabsf(tris[v].z - corners[i][k].z) < 1e-3f) { seen[i][k] = true; matched = true; }
		if (!matched) ++strays;
	}
	CHECK(vertices == 3 * 6 * 6);                                       // three boxes of six faces, two triangles each
	CHECK(strays == 0);
	for (int i = 0; i < 3; ++i) for (int k = 0; k < 8; ++k) CHECK(seen[i][k]);
	CHECK(WorldState().changers.size() == 1 && WorldState().changers[0].shapes.size() == 3);
	CHECK(WorldState().changers[0].largest == 0);                       // the wall: 2.4 x 10 x 12 m
}

// A sphere changer (l12_stancia's exit_to_sarcofag_01, R 3.362) is drawn as a sphere: every vertex of its
// filled surface lies on the sphere, none at the corners of the cube around it; its outline stays on it too.
static void level_changer_sphere_drawn_as_a_sphere()
{
	CFakeModel m;
	const SVec c = V(25, 4, 60);
	const float r = 3.362f;
	SLevelChangerView lc = ChangerTestView("exit_to_sarcofag_01", "l12u_sarcofag");
	lc.shapes.push_back(ChangerTestSphere(c, r));
	m.changer_views.push_back(lc);
	SRig rig(&m);
	rig.frame = MakeFrame(V(5, 20, 40), c);
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	const ui::Color face = WithAlpha(kWorldChanger, kWorldChangerFace);
	size_t vertices = 0, off = 0;
	const std::vector<SWorldVertex>& tris = rig.list.Tris(false);
	for (size_t v = 0; v < tris.size(); ++v)
	{
		if (tris[v].color != face) continue;
		++vertices;
		const float d = Length(Sub(V(tris[v].x, tris[v].y, tris[v].z), c));
		if (fabsf(d - r) > 1e-3f) ++off;
	}
	CHECK(vertices == (size_t)kWorldSphereRings * kWorldSphereSegments * 6);
	CHECK(off == 0);
	// The outline's bands near the sphere (the demo's look rows share the colour, far from it): a band
	// is a few centimetres wide here, the cube's corners would be r * 1.73 away.
	size_t edges = 0, beside = 0;
	for (size_t v = 0; v < tris.size(); ++v)
	{
		if (tris[v].color != kWorldChanger) continue;
		const float d = Length(Sub(V(tris[v].x, tris[v].y, tris[v].z), c));
		if (d > 3 * r) continue;
		++edges;
		if (fabsf(d - r) > 0.2f) ++beside;
	}
	CHECK(edges == 3 * (size_t)kWorldSphereSegments * 6);               // three great circles of bands
	CHECK(beside == 0);
	CHECK(FindText(log, "to l12u_sarcofag") != 0);
	// From inside the sphere only the outline is drawn.
	rig.frame = MakeFrame(V(c.x + 1, c.y, c.z), V(c.x + 10, c.y, c.z));
	rig.Idle();
	size_t inside = 0;
	for (size_t v = 0; v < rig.list.Tris(false).size(); ++v) if (rig.list.Tris(false)[v].color == face) ++inside;
	CHECK(inside == 0);
}

// The contact goes to the changer whose nearest shape is nearest to the contact's sample, and the time
// stands above that shape; a changer without the contact has its label above its largest shape. Changer
// a has a small box 5 m from the contact and a large box far away; changer b a sphere 2.1 m from it and a
// large box far away (the middle of b's shapes is far from the contact).
static void level_changer_contact_and_label_by_nearest_shape()
{
	CSyntheticPath m;
	SLevelChangerView a = ChangerTestView("changer_a", "dest_a"), b = ChangerTestView("changer_b", "dest_b");
	a.shapes.push_back(ChangerTestBox(V(6, 1, 20), V(1, 0, 0), V(0, 1, 0), V(0, 0, 1)));
	a.shapes.push_back(ChangerTestBox(V(30, 5, 50), V(6, 0, 0), V(0, 4, 0), V(0, 0, 6)));
	const SVec sphere = V(0, 1, 23.5f);
	b.shapes.push_back(ChangerTestSphere(sphere, 1.5f));
	b.shapes.push_back(ChangerTestBox(V(-30, 5, 0), V(6, 0, 0), V(0, 4, 0), V(0, 0, 6)));
	m.changer_views.push_back(a); m.changer_views.push_back(b);
	m.samples.clear(); ++m.changes;
	const int notice = 200;
	for (size_t i = 0; i < 300; ++i)
	{
		SSample s;
		memset(&s, 0, sizeof(s));
		s.tick = i; s.steps = i; s.time_ms = (unsigned)(i * 10);
		s.pos[0] = 0; s.pos[1] = 0; s.pos[2] = 0.1f * i;                // along +z, the contact at z = 20
		s.vel[2] = 10;
		if ((int)i >= notice) s.notices |= kNoticeLevelChanger;
		m.samples.push_back(s);
	}
	SRig rig(&m);
	rig.frame = MakeFrame(V(0, 70, -40), V(0, 0, 22));
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	CHECK(WorldState().changer_contact_at == 1);
	CHECK(WorldState().changer_contact_shape == 0);
	char want[64];
	snprintf(want, sizeof(want), "reached about %.2f s", notice * 0.01f);
	const STextRun* time = FindText(log, want);
	const STextRun* to_a = FindText(log, "to dest_a");
	const STextRun* to_b = FindText(log, "to dest_b");
	CHECK(time != 0 && to_a != 0 && to_b != 0);
	if (!time || !to_a || !to_b) return;
	float sx, sy, ax, ay;
	CHECK(rig.ToScreen(V(sphere.x, sphere.y + 1.5f, sphere.z), sx, sy));
	CHECK(rig.ToScreen(V(30, 9, 50), ax, ay));                           // the top of a's large box
	CHECK(fabsf(time->x + time->w * 0.5f - sx) < 2);
	CHECK(fabsf(to_b->x + to_b->w * 0.5f - sx) < 2);
	CHECK(to_b->ink.y1 <= sy);
	CHECK(fabsf(to_a->x + to_a->w * 0.5f - ax) < 2);
	CHECK(to_a->ink.y1 <= ay);
}

// Minor findings: Left Ctrl makes the move drag finer; a placed gate's yaw is in tenths; a
// read-only script takes no handle drag (no edit, no group, no toast).
static void ctrl_fine_move_tenths_and_read_only()
{
	CFakeModel m;
	m.Seek(412);
	SRig rig(&m);
	const int row = YawGateRow(rig);
	CHECK(row >= 0);
	if (row < 0) return;
	const int gate = rig.nodes[row].node;
	rig.view.selected_nodes.push_back(gate);
	rig.view.snap = eSnapOff;
	rig.frame = MakeFrame(V(-10, 6.5f, 8), V(-17.5f, 0.3f, 18.5f));
	rig.Idle();
	const SWorldHandles& h = WorldState().handles;
	CHECK(h.gate);
	if (!h.gate) return;
	const tasg::SZone z0 = ZoneOfNode(m.Document(), gate);
	const float hx = h.move[0], hy = h.move[1];
	rig.DragTo(hx, hy, hx + 100, hy);
	const float coarse = fabsf(ZoneOfNode(m.Document(), gate).center.x - z0.center.x) + fabsf(ZoneOfNode(m.Document(), gate).center.z - z0.center.z);
	CHECK(m.Undo());
	rig.Idle();
	rig.DragTo(hx, hy, hx + 100, hy, false, false, true);
	const float fine = fabsf(ZoneOfNode(m.Document(), gate).center.x - z0.center.x) + fabsf(ZoneOfNode(m.Document(), gate).center.z - z0.center.z);
	CHECK(coarse > 0.5f && fine > 0 && fabsf(fine - coarse * kDragFine) < coarse * 0.05f);
	CHECK(m.Undo());
	// A gate placed on the trail: its yaw in tenths of a degree.
	float x, y;
	rig.frame = MakeFrame(V(-10, 50, -18), V(-10, 0, 30));
	rig.Idle();
	CHECK(rig.ToScreen(PosOf(m.Sample(250)), x, y));
	rig.view.armed_element = eElGate;
	rig.Click(x, y);
	CHECK(rig.view.selected_nodes.size() == 1);
	if (rig.view.selected_nodes.size() == 1)
	{
		const float yaw = ZoneOfNode(m.Document(), rig.view.selected_nodes[0]).yaw_deg;
		CHECK(fabsf(yaw * 10 - floorf(yaw * 10 + 0.5f)) < 1e-3f);
	}
	// Read-only: a press on the handle is a click. (The gate placed above came before it: its row
	// is looked up again, and its handle is drawn.)
	m.SetReadOnly("test");
	const int row_again = YawGateRow(rig);
	CHECK(row_again >= 0);
	if (row_again < 0) return;
	rig.view.selected_nodes.assign(1, rig.nodes[row_again].node);
	rig.frame = MakeFrame(V(-10, 6.5f, 8), V(-17.5f, 0.3f, 18.5f));
	rig.Idle();
	CHECK(h.gate);
	const size_t applied = m.applied.size();
	{
		SInput in = MakeInput(h.move[0], h.move[1], 0); Press(in); rig.Frame(in);
		in = MakeInput(h.move[0] + 50, h.move[1], 0); Hold(in); rig.Frame(in);
		CHECK(!rig.result.dragging);                                     // no handle drag began
		in = MakeInput(h.move[0] + 50, h.move[1], 0); Release(in); rig.Frame(in);
	}
	rig.DragTo(h.move[0], h.move[1], h.move[0] + 100, h.move[1]);
	CHECK(m.applied.size() == applied);
	std::string toast; int kind;
	CHECK(!m.TakeToast(toast, kind));
	CHECK(!m.Interactive());
	// Read-only: Alt and the wheel on a timer's row change nothing and say nothing.
	int timer = -1;
	for (size_t i = 0; i < rig.nodes.size() && timer < 0; ++i) if (!rig.nodes[i].is_jump && rig.nodes[i].title.compare(0, 5, "Timer") == 0) timer = rig.nodes[i].node;
	CHECK(timer > 0);
	rig.view.selected_nodes.assign(1, timer);
	PanelState().toast_texts.clear();
	{ SInput in = MakeInput(960, 540, 0); in.alt = true; in.wheel = 1; rig.Frame(in); }
	CHECK(m.applied.size() == applied && PanelState().toast_texts.empty() && !rig.ctx.Toolkit().wheel_used);
}

// ---------------------------------------------------------------------------------------------
// Fix round 3
// ---------------------------------------------------------------------------------------------
// A live run that grows by 300 samples a frame up to 170 000, against a predicted path of 180 000
// from which it differs: the live path is indexed by appending and the level changers are looked
// for in the new samples only, so no frame reads more than 40 000 samples.
static void growing_live_path_is_indexed_by_appending()
{
	CSyntheticPath m;
	m.Line(180000, 0, 0.05f);
	m.live = m.samples;
	for (size_t i = 0; i < m.live.size(); ++i) m.live[i].pos[0] += 0.3f;   // beside the predicted path
	m.differs_at = 0;
	SRig rig(&m);
	rig.frame = MakeFrame(V(0.5f, 3.0f, 4000), V(0.f, 0.f, 4100));
	rig.Idle();                                                          // indexes the predicted path
	size_t worst = 0;
	for (m.live_count = 300; m.live_count <= 170000; m.live_count += 300)
	{
		m.samples_read = 0;
		rig.Idle(960, 700);
		if (m.samples_read > worst) worst = m.samples_read;
	}
	printf("  most samples read in a frame of the growing live run: %u\n", (unsigned)worst);
	CHECK(worst <= 40000);
	// The live index is the one a build from sample 0 makes.
	rig.Idle(960, 700);                                                  // the last count of the loop, appended
	const SWorldPathIndex grown = WorldState().path_index[1];
	ResetWorldState();
	rig.Idle(960, 700);
	const SWorldPathIndex& fresh = WorldState().path_index[1];
	CHECK(grown.count == fresh.count && grown.arc == fresh.arc && grown.walls == fresh.walls && grown.bots == fresh.bots && grown.chunk_len == fresh.chunk_len);
	bool same_boxes = grown.chunk_lo.size() == fresh.chunk_lo.size();
	for (size_t c = 0; same_boxes && c < grown.chunk_lo.size(); ++c)
		same_boxes = grown.chunk_lo[c].x == fresh.chunk_lo[c].x && grown.chunk_lo[c].z == fresh.chunk_lo[c].z && grown.chunk_hi[c].x == fresh.chunk_hi[c].x && grown.chunk_hi[c].z == fresh.chunk_hi[c].z;
	CHECK(same_boxes);
}

// A path that changes every frame (a drag that simulates again) costs one pass over it per revision.
static void changing_path_costs_one_pass()
{
	CSyntheticPath m;
	m.Line(180000, 0, 0.05f);
	SRig rig(&m);
	rig.frame = MakeFrame(V(0.5f, 3.0f, 4000), V(0.f, 0.f, 4100));
	rig.Idle();
	size_t worst = 0;
	for (int k = 0; k < 4; ++k)
	{
		m.Line(180000, k * 0.5f, 0.05f);                                  // a new revision
		m.samples_read = 0;
		rig.Idle(960, 700);
		if (m.samples_read > worst) worst = m.samples_read;
	}
	printf("  most samples read in a frame with a new path: %u\n", (unsigned)worst);
	CHECK(worst <= 180000 + 40000);                                      // the index's one pass and the frame's own reads
}

// A steady frame (nothing changed: path, document, selection, pointer) makes at most 50 heap
// allocations in BuildWorld, also with a gate selected and a tile armed.
static void steady_frame_allocates_next_to_nothing()
{
	CFakeModel m;
	SRig rig(&m);
	for (int armed = 0; armed < 2; ++armed)
	{
		rig.view.armed_element = armed ? eElGate : -1;
		const std::vector<int> gates = GateNodes(m.Document());
		rig.view.selected_nodes.assign(1, gates.empty() ? 1 : gates[0]);
		rig.Idle(900, 600);
		rig.Idle(900, 600);
		size_t worst = 0;
		for (int k = 0; k < 3; ++k) { rig.Idle(900, 600); if (rig.world_allocations > worst) worst = rig.world_allocations; }
		printf("  heap allocations of a steady frame%s: %u\n", armed ? " with a tile armed" : "", (unsigned)worst);
		CHECK(worst <= 50);
	}
}

// Around a selected gate the discs of other rows stand outside the gizmo, the dial and its tag; the
// dial's radius differs from the gate's yaw ring (also for a new gate's default size, ring 1.6 m).
static void room_around_a_selected_gate()
{
	CFakeModel m;
	m.Seek(412);
	SRig rig(&m);
	const int row = YawGateRow(rig);
	CHECK(row >= 0);
	if (row < 0) return;
	rig.view.selected_nodes.assign(1, rig.nodes[row].node);
	rig.frame = MakeFrame(V(-10, 6.5f, 8), V(-17.5f, 0.3f, 18.5f));
	rig.Idle();
	rig.Idle();
	float keep[12];
	SFrameContext f = { &rig.ctx, &m, &rig.view, &rig.nodes };
	rig.ctx.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
	const int circles = GizmoKeepOut(f, rig.frame, keep);
	rig.ctx.EndFrame();
	CHECK(circles >= 2);
	const SWorldState& s = WorldState();
	const float radius = kWorldDiscR;                                   // draw scale 1
	int others = 0;
	for (size_t k = 0; k < s.disc_nodes.size(); ++k)
	{
		if (s.disc_nodes[k] == rig.nodes[row].node) continue;
		++others;
		for (int c = 0; c < circles; ++c)
		{
			const float dx = s.disc_xy[k * 2] - keep[c * 3], dy = s.disc_xy[k * 2 + 1] - keep[c * 3 + 1];
			CHECK(sqrtf(dx * dx + dy * dy) >= keep[c * 3 + 2] + radius - 1);
		}
	}
	CHECK(others > 0);
	// The dial and the yaw ring of a default gate (half length 1: ring 1 + kWorldRingMarginM).
	tasg::SZone zone; memset(&zone, 0, sizeof(zone));
	CHECK(tasg::ParseZoneText("zone(0, 1.5, 0 | 1, 1.5, 0.1, 0, 0)", zone));
	gizmo_detail::SGatePoints g; gizmo_detail::GatePoints(zone, g);
	CFakeModel gate_model(std::string("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\n\r\n[script_event]\r\nyaw(0)\r\nzone(0, 1.5, 0 | 1, 1.5, 0.1, 0, 0); yaw(10)\r\n"));
	std::vector<SNodeView> rows; BuildNodeViews(gate_model, rows);
	ResetWorldState();
	CHECK(rows.size() >= 2);
	if (rows.size() >= 2) CHECK(fabsf(gizmo_detail::DialRadiusM(gate_model, rows[1]) - g.ring) >= kWorldDialRingGapM - 1e-4f);
}

// A route of 300 jumps, all seen by the camera: a steady frame neither reads the jumps' samples again
// nor builds their pills' texts again; no frame after the first reads more than 40 000 samples or
// makes more than 50 heap allocations.
static void many_jumps_steady_frame()
{
	std::string text = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\n\r\n[script_event]\r\nyaw(0); +forward\r\n";
	for (int k = 0; k < 300; ++k) text += "waitPH(20); +jump; airborne(); -jump; ground()\r\n";
	CFakeModel m(text);
	SRig rig(&m);
	int jumps = 0;
	for (size_t i = 0; i < rig.nodes.size(); ++i) if (rig.nodes[i].is_jump && rig.nodes[i].reached) ++jumps;
	CHECK(jumps == 300);
	float lo = 1e9f, hi = -1e9f;
	for (size_t t = 0; t < m.SampleCount(); ++t) { const float z = m.Sample(t).pos[2]; if (z < lo) lo = z; if (z > hi) hi = z; }
	const float mid = (lo + hi) * 0.5f, reach = (hi - lo) * 0.5f;
	rig.frame = MakeFrame(V(0.5f, reach * 1.2f + 20, mid), V(0, 0, mid));
	float x0, y0, x1, y1;
	CHECK(rig.ToScreen(V(0, 0, lo), x0, y0) && rig.ToScreen(V(0, 0, hi), x1, y1));      // the camera sees the whole route
	rig.Idle();
	size_t worst_reads = 0, worst_allocations = 0;
	for (int k = 0; k < 4; ++k)
	{
		m.samples_read = 0;
		rig.Idle();
		if (m.samples_read > worst_reads) worst_reads = m.samples_read;
		if (rig.world_allocations > worst_allocations) worst_allocations = rig.world_allocations;
	}
	printf("  300 jumps in view, steady frame: %u samples read, %u allocations\n", (unsigned)worst_reads, (unsigned)worst_allocations);
	CHECK(worst_reads <= 40000);
	CHECK(worst_allocations <= 50);
	CHECK(WorldState().jump_shown.size() == 300);                         // every pill's apex in view: the cache is exercised for all of them
}

// A gate item cached by the world layer that is no longer a gate (a model that changed its document
// without a new revision) is left alone: ApplyZone sends nothing for an item past the end or for an
// item that is not a zone wait.
static void stale_gate_item_sends_nothing()
{
	CFakeModel m;
	SRig rig(&m);
	SFrameContext f = { &rig.ctx, &m, &rig.view, &rig.nodes };
	tasg::SZone zone; memset(&zone, 0, sizeof(zone));
	zone.extents.x = zone.extents.y = zone.extents.z = 1;
	const size_t applied = m.applied.size();
	const std::string before = WriteScript(m.Document());
	gizmo_detail::ApplyZone(f, 0, zone);                                       // item 0 is no gate
	gizmo_detail::ApplyZone(f, (int)m.Document().items.size() + 5, zone);       // past the end
	m.EndEditGroup();
	CHECK(m.applied.size() == applied);
	CHECK(WriteScript(m.Document()) == before);
}

// The yaw handles write three decimals: a row's yaw, and a gate's zone yaw.
static void world_yaw_drag_writes_three_decimals()
{
	CFakeModel m;
	SRig rig(&m);
	SFrameContext f = { &rig.ctx, &m, &rig.view, &rig.nodes };
	const int row = YawGateRow(rig);
	CHECK(row >= 0);
	if (row < 0) return;
	gizmo_detail::ApplyYaw(f, rig.nodes[row].node, 37.12345f);
	m.EndEditGroup(); world_detail::CloseGroup(f);
	CHECK(WriteScript(m.Document()).find("yaw(37.123)") != std::string::npos);
	int item = -1;
	for (size_t i = 0; i < m.Document().items.size(); ++i)
		if (m.Document().items[i].kind == eItemWait && m.Document().items[i].info.opcode == tasg::opWaitZone && m.Document().items[i].info.has_zone) { item = (int)i; break; }
	CHECK(item >= 0);
	if (item < 0) return;
	tasg::SZone z = m.Document().items[item].info.zone;
	z.yaw_deg = 10.1236f;
	gizmo_detail::ApplyZone(f, item, z);
	m.EndEditGroup(); world_detail::CloseGroup(f);
	CHECK(m.Document().items[item].info.zone.yaw_deg == 10.124f);
	z.yaw_deg = 10.0004f;
	gizmo_detail::ApplyZone(f, item, z);
	m.EndEditGroup(); world_detail::CloseGroup(f);
	CHECK(m.Document().items[item].info.zone.yaw_deg == 10.f);
}

// Around a selected gate the dial's value tag touches no handle of the gate, and the badges of the
// selected row keep clear of the handles, the dial's knob and its tag (the view of world_gizmo).
static void selected_gate_tag_and_badges_clear()
{
	CFakeModel m;
	m.Seek(412);
	SRig rig(&m);
	const int row = YawGateRow(rig);
	CHECK(row >= 0);
	if (row < 0) return;
	rig.view.selected_nodes.assign(1, rig.nodes[row].node);
	const SVec views[2][2] = { { V(-10, 6.5f, 8), V(-17.5f, 0.3f, 18.5f) }, { V(-12, 7.f, 4), V(-17.6f, 0.9f, 18.3f) } };
	for (int view = 0; view < 2; ++view)
	{
		ResetWorldState();
		rig.frame = MakeFrame(views[view][0], views[view][1]);
		rig.Idle();
		rig.Idle();
		const SWorldState& s = WorldState();
		CHECK(s.handles.gate && s.handles.dial);
		if (!s.handles.gate || !s.handles.dial) return;
		const float half = kWorldHandlePx * 0.5f + kWorldHandleLine;     // draw scale 1
		const SRect tag = { s.handles.dial_tag[0], s.handles.dial_tag[1], s.handles.dial_tag[2], s.handles.dial_tag[3] };
		float pts[7][2];
		for (int k = 0; k < 4; ++k) { pts[k][0] = s.handles.face[k][0]; pts[k][1] = s.handles.face[k][1]; }
		pts[4][0] = s.handles.lift[0]; pts[4][1] = s.handles.lift[1]; pts[5][0] = s.handles.turn[0]; pts[5][1] = s.handles.turn[1]; pts[6][0] = s.handles.move[0]; pts[6][1] = s.handles.move[1];
		for (int k = 0; k < 7; ++k)
		{
			const SRect h = MakeRect(pts[k][0] - half, pts[k][1] - half, half * 2, half * 2);
			CHECK(!BoxesMeet(h, tag));
			if (BoxesMeet(h, tag)) printf("  ... view %d: handle %d at %g, %g meets the tag %g,%g..%g,%g\n", view, k, pts[k][0], pts[k][1], tag.x0, tag.y0, tag.x1, tag.y1);
		}
		// The selected row's badges.
		int disc = -1;
		for (size_t k = 0; k < s.disc_nodes.size(); ++k) if (s.disc_nodes[k] == rig.nodes[row].node) disc = (int)k;
		CHECK(disc >= 0 && (size_t)disc < s.badge_x.size());
		if (disc < 0 || (size_t)disc >= s.badge_x.size()) return;
		std::vector<SWorldBadge> badges; NodeBadges(m, rig.nodes[row], badges);
		CHECK(!badges.empty());
		const world_detail::SCam cam(rig.frame, 1);
		const float bh = Snap(kWorldBadgeH), x0 = Snap(s.badge_x[disc] + kWorldBadgeDx), y = s.disc_xy[disc * 2 + 1];
		const SRect band = MakeRect(x0, Snap(y - bh * 0.5f), world_detail::BadgesWidth(rig.ctx.Draw(), cam, badges), bh);
		for (int k = 0; k < 7; ++k)
		{
			const SRect h = MakeRect(pts[k][0] - half, pts[k][1] - half, half * 2, half * 2);
			CHECK(!BoxesMeet(h, band));
			if (BoxesMeet(h, band)) printf("  ... view %d: handle %d at %g, %g meets the badges %g,%g..%g,%g\n", view, k, pts[k][0], pts[k][1], band.x0, band.y0, band.x1, band.y1);
		}
		const float knob = kWorldDialKnobR + kWorldDialKnobLine;
		CHECK(!BoxesMeet(MakeRect(s.handles.dial_knob[0] - knob, s.handles.dial_knob[1] - knob, knob * 2, knob * 2), band));
		CHECK(!BoxesMeet(tag, band));
	}
	// The gate's base is forgotten once no gate is drawn.
	rig.view.selected_nodes.clear(); rig.Idle();
	CHECK(WorldState().gizmo_base_node == -1);
}

// ---------------------------------------------------------------------------------------------
// Front-end polish 1
// ---------------------------------------------------------------------------------------------
// A flowing dash moves away from its base colour: on the near-white run (7 m/s) it darkens.
static void flow_dash_darkens_on_a_light_run()
{
	CSyntheticPath m(StandingScript(1));
	m.changers = false;
	m.Line(2000, 0, 0.07f);                                              // 7 m/s
	SRig rig(&m);
	rig.frame = MakeFrame(V(30, 150, 70), V(0, 0, 70));
	m.Play(1);
	rig.Idle();
	CHECK(rig.list.CountColor(false, Mix(SpeedColor(7), kOnAccent, kWorldFlowLift)) > 0);
	CHECK(rig.list.CountColor(false, Mix(SpeedColor(7), kWhite, kWorldFlowLift)) == 0);
}

// With a row selected, the halo outside its stretch has kWorldPaleHaloAlpha of what it had: the
// selected stretch glows, the rest is a clean line (its core keeps kWorldPaleAlpha).
static void selected_stretch_glows()
{
	CSyntheticPath m(StandingScript(3));
	m.changers = false;
	m.Line(2000, 0, 0.07f);
	SRig rig(&m);
	rig.frame = MakeFrame(V(30, 150, 70), V(0, 0, 70));
	CHECK(rig.nodes.size() == 4);
	if (rig.nodes.size() != 4) return;
	rig.view.selected_nodes.assign(1, rig.nodes[3].node);                // its stretch: from its tick to the end
	rig.Idle();
	const Color c = SpeedColor(7), pale = WithAlpha(c, kWorldPaleAlpha);
	CHECK(rig.list.CountColor(false, WithAlpha(c, kWorldHaloAlpha)) > 0);                           // inside
	CHECK(rig.list.CountColor(false, WithAlpha(pale, kWorldHaloAlpha * kWorldPaleHaloAlpha)) > 0);   // outside
	CHECK(rig.list.CountColor(false, WithAlpha(pale, kWorldHaloAlpha)) == 0);
	CHECK(rig.list.CountColor(false, pale) > 0);
}

// The selected disc has a white edge; a disc under the pointer while placing gets a thin, fainter
// ring, never a full kAccentHot one; a released key's badge is hollow (its outline in the key's colour).
static void selected_disc_hover_ring_and_hollow_badge()
{
	CFakeModel m;
	SRig rig(&m);
	rig.Idle();
	const SWorldState& s = WorldState();
	const std::vector<int> gates = GateNodes(m.Document());
	CHECK(gates.size() >= 2);
	if (gates.size() < 2) return;
	int at = -1, other = -1;
	for (size_t i = 0; i < s.disc_nodes.size(); ++i) { if (s.disc_nodes[i] == gates[0] && s.disc_count[i] == 1) at = (int)i; if (s.disc_nodes[i] == gates[1] && s.disc_count[i] == 1) other = (int)i; }
	CHECK(at >= 0 && other >= 0);
	if (at < 0 || other < 0) return;
	const float x = s.disc_xy[at * 2], y = s.disc_xy[at * 2 + 1], ox = s.disc_xy[other * 2], oy = s.disc_xy[other * 2 + 1];
	const SRect disc = MakeRect(x - kWorldDiscR - 2, y - kWorldDiscR - 2, kWorldDiscR * 2 + 4, kWorldDiscR * 2 + 4);
	const SRect other_ring = MakeRect(ox - kWorldDiscSelR - 3, oy - kWorldDiscSelR - 3, kWorldDiscSelR * 2 + 6, kWorldDiscSelR * 2 + 6);
	rig.view.selected_nodes.assign(1, gates[0]);
	rig.view.armed_element = eElGate;
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle(ox, oy);
	rig.Idle(ox, oy);
	rig.ctx.Draw().SetLog(0);
	CHECK(CountFills(log, kWhite, disc) > 0);
	CHECK(CountFills(log, WithAlpha(kAccentHot, kWorldDiscHotAlpha), other_ring) > 0);
	CHECK(CountFills(log, kAccentHot, other_ring) == 0);
	CHECK(CountFillsMeeting(log, WithAlpha(kCatKeys, kWorldBadgeReleasedLine), MakeRect(0, 0, kW, kH)) > 0);   // "W" released at Timer 100 steps
	rig.view.armed_element = -1;
}

// A growing live run reads no level changer once the changers' views are built: the entries are
// looked for with the views' boxes.
static void growing_live_run_copies_no_changer()
{
	CSyntheticPath m;
	m.Line(20000, 0, 0.05f);
	m.live = m.samples;
	m.differs_at = 0;
	SRig rig(&m);
	rig.frame = MakeFrame(V(0.5f, 60.f, 75), V(0.f, 0.f, 76));
	m.live_count = 300;
	rig.Idle();
	rig.Idle();
	CHECK(m.LevelChangerCount() > 0);
	m.changer_reads = 0;
	for (m.live_count = 600; m.live_count <= 6000; m.live_count += 300) rig.Idle();
	CHECK(m.changer_reads == 0);
	if (m.changer_reads) printf("  ... %u LevelChanger calls over the growing frames\n", (unsigned)m.changer_reads);
}

// The dial's tag stands where GizmoKeepOut and GizmoObstacles say: over views around a selected
// gate (some of them with the move handle moved out of a disc), the tag GizmoObstacles returns is the
// tag DrawGizmos drew.
static void dial_tag_where_the_keep_out_says()
{
	CFakeModel m;
	m.Seek(412);
	SRig rig(&m);
	const int row = YawGateRow(rig);
	CHECK(row >= 0);
	if (row < 0) return;
	rig.view.selected_nodes.assign(1, rig.nodes[row].node);
	int compared = 0, moved = 0, differ = 0;
	for (int k = 0; k < 240; ++k)
	{
		const float a = k * 0.0731f * 6.2832f, r = 3.f + (k % 7) * 1.5f;
		const SVec target = V(-17.5f, 0.3f, 18.5f);
		rig.frame = MakeFrame(V(target.x + r * cosf(a), 1.5f + (k % 5) * 1.5f, target.z + r * sinf(a)), target);
		rig.Idle();
		rig.Idle();
		const SWorldState& s = WorldState();
		if (!s.handles.gate || !s.handles.dial) continue;
		float obstacles[27]; SRect tag;
		SFrameContext f = { &rig.ctx, &m, &rig.view, &rig.nodes };
		rig.ctx.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
		GizmoObstacles(f, rig.frame, obstacles, tag);
		rig.ctx.EndFrame();
		++compared;
		{ float pts[14]; const world_detail::SCam cam(rig.frame, 1); const int n = gizmo_detail::GateHandlePoints(cam, m, rig.nodes[row], pts); if (n > 0 && (pts[(n - 1) * 2] != s.handles.move[0] || pts[(n - 1) * 2 + 1] != s.handles.move[1])) ++moved; }
		const bool same = tag.x0 == s.handles.dial_tag[0] && tag.y0 == s.handles.dial_tag[1] && tag.x1 == s.handles.dial_tag[2] && tag.y1 == s.handles.dial_tag[3];
		if (!same) ++differ;
	}
	printf("  dial tag compared in %d views, the move handle moved in %d\n", compared, moved);
	CHECK(compared > 10);
	CHECK(differ == 0);
	// A constructed view: a disc covers the gate's foot, the move handle is pushed out of it to
	// within reach of the up-right tag, and the tag takes another corner. GizmoObstacles must
	// return that tag, not the up-right one that the gate's own handle points alone would give.
	rig.frame = MakeFrame(V(-30.9633f, 14.8f, 23.6413f), V(-16.f, 0.3f, 20.f));
	rig.Idle();
	rig.Idle();
	const SWorldState& s = WorldState();
	CHECK(s.handles.gate && s.handles.dial);
	if (!s.handles.gate || !s.handles.dial) return;
	const world_detail::SCam cam(rig.frame, 1);
	float pts[14];
	const int n = gizmo_detail::GateHandlePoints(cam, m, rig.nodes[row], pts);
	CHECK(n > 0 && (pts[(n - 1) * 2] != s.handles.move[0] || pts[(n - 1) * 2 + 1] != s.handles.move[1]));     // the move handle moved
	float yaw = 0;
	YawItemOf(m, rig.nodes[row], &yaw);
	char text[32];
	snprintf(text, sizeof(text), "yaw %.3f", yaw);
	CDrawList& d = rig.ctx.Draw();
	const SRect without_base = gizmo_detail::DialTag(cam, d.TextWidth(eFontSmall, text), d.LineHeight(eFontSmall), s.handles.dial_knob[0], s.handles.dial_knob[1], pts, n);
	const bool drawn_up_right = s.handles.dial_tag[0] > s.handles.dial_knob[0] && s.handles.dial_tag[3] < s.handles.dial_knob[1];
	CHECK(!drawn_up_right);
	CHECK(without_base.x0 != s.handles.dial_tag[0] || without_base.y0 != s.handles.dial_tag[1]);         // the base changed the corner
	float obstacles[27]; SRect tag;
	SFrameContext f = { &rig.ctx, &m, &rig.view, &rig.nodes };
	rig.ctx.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
	GizmoObstacles(f, rig.frame, obstacles, tag);
	rig.ctx.EndFrame();
	CHECK(tag.x0 == s.handles.dial_tag[0] && tag.y0 == s.handles.dial_tag[1] && tag.x1 == s.handles.dial_tag[2] && tag.y1 == s.handles.dial_tag[3]);
}

// A new live run from the same start, first seen with more samples than the old run had (no frame
// was built while it restarted), is indexed from sample 0: its index is the one a fresh build makes,
// and the contact with a level changer is looked for again.
static void new_live_run_from_the_same_start()
{
	CSyntheticPath m;
	m.Line(3000, 0, 0.05f);
	m.live = m.samples;
	m.differs_at = 0;
	SRig rig(&m);
	rig.frame = MakeFrame(V(0.5f, 60.f, 75), V(0.f, 0.f, 76));
	m.live_count = 1000;
	rig.Idle();
	// The new run: the same first sample, then off to the side, 2000 samples at once.
	for (size_t i = 1; i < m.live.size(); ++i) m.live[i].pos[0] += 0.01f * (float)i;
	m.live_count = 2000;
	rig.Idle();
	const SWorldPathIndex grown = WorldState().path_index[1];
	ResetWorldState();
	rig.Idle();
	const SWorldPathIndex& fresh = WorldState().path_index[1];
	CHECK(grown.count == fresh.count && grown.arc == fresh.arc && grown.chunk_len == fresh.chunk_len);
	bool same_boxes = grown.chunk_lo.size() == fresh.chunk_lo.size();
	for (size_t c = 0; same_boxes && c < grown.chunk_lo.size(); ++c)
		same_boxes = grown.chunk_lo[c].x == fresh.chunk_lo[c].x && grown.chunk_hi[c].x == fresh.chunk_hi[c].x;
	CHECK(same_boxes);
	CHECK(grown.first_notice == fresh.first_notice);                   // the contact with a changer is looked for again
}

// The compared path's trail thins by the main trail's rule: 180 000 samples seen from far above give
// about one band per chunk of kWorldChunkSamples, far fewer than kStatsTrailMaxPoints; seen from
// close by, its near part keeps points about kWorldMinStepPx apart.
static void compare_trail_strides_like_the_main_trail()
{
	CSyntheticPath m(StandingScript(1));
	m.changers = false;
	m.Line(2, 90, 0.05f);                                                // the main trail: one step, off to the side
	CSyntheticPath other;
	other.Line(180000, 0, 0.05f);
	SRig rig(&m);
	SPanelState& st = PanelState();
	st.cmp_source = 1; st.cmp_snapshot = -1; st.cmp_hash = m.StartHash(); st.cmp_comparable = true;
	// One band: the vertices of one step of the compared trail.
	for (size_t i = 0; i < 2; ++i) st.cmp_path.Push(other.Sample(i));
	++st.cmp_generation;
	rig.frame = MakeFrame(V(1, 5, -3), V(0, 0, 0));
	rig.Idle();
	const size_t per_band = rig.list.CountColor(false, kStatsCompare);
	CHECK(per_band > 0);
	st.cmp_path.Clear();
	for (size_t i = 0; i < other.SampleCount(); ++i) st.cmp_path.Push(other.Sample(i));
	++st.cmp_generation;
	rig.frame = MakeFrame(V(1, 9000, 4500), V(0, 0, 4500));
	rig.Idle();
	const size_t far = rig.list.CountColor(false, kStatsCompare);
	const size_t chunks = other.SampleCount() / (size_t)kWorldChunkSamples + 1;
	CHECK(far > 0);
	CHECK(far <= per_band * (chunks + 1));
	if (!(far <= per_band * (chunks + 1))) printf("  far camera: %u vertices, %u a band, %u chunks\n", (unsigned)far, (unsigned)per_band, (unsigned)chunks);
}

// E-M7: the keys of [editor] are read without regard to case, as the document writes them: a
// hand-written "Split_1" is split 1, and the next split is split_2 (not a replacement of the user's).
static void editor_keys_without_case()
{
	SDocument doc;
	CHECK(ParseScript("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nwaitPH(1)\r\n\r\n[editor]\r\nSplit_1 = zone(1, 2, 3 | 1, 1, 1, 0, 0)\r\n", "test", doc));
	CHECK(element_detail::EditorValue(doc, "split_1") != 0);
	tasg::SZone zone;
	CHECK(tasg::ParseZoneText("4, 5, 6 | 1, 1, 1, 0, 0", zone));
	const SEdit edit = element_detail::SplitEdit(doc, zone);
	CHECK(edit.text.compare(0, 8, "split_2=") == 0);
}

// ---------------------------------------------------------------------------------------------
// Thrown projectiles (design 2026-11-27-tas-fire-zoom-prediction, 5.4)
// ---------------------------------------------------------------------------------------------
// A path along +z with the throws of the test's making (the fake model's public throws), a playhead
// and a SimulatedTo of its own (the fake's own path is the standing script's: its Seek would clamp).
class CThrowPath : public CSyntheticPath {
public:
	unsigned playhead; size_t sim_to;
	CThrowPath() : CSyntheticPath(StandingScript(1)), playhead(0), sim_to(SIZE_MAX) { changers = false; Line(2000, 0, 0.07f); }
	virtual unsigned Playhead() const { return playhead; }
	virtual size_t SimulatedTo() const { return sim_to < samples.size() ? sim_to : samples.size(); }
};

// A throw from (x, 1.5, z) towards +x: a straight fall-off arc of `flight` points to its first impact
// at point `impact`, then at rest there up to the end; a grenade ends end - index ticks after its
// throw (the fuse), so the flight has a point per sample up to end_index.
static SThrowView MakeThrow(unsigned kind, const char* section, unsigned index, unsigned end_index, int impact, float x, float z)
{
	SThrowView v;
	memset(&v.t, 0, sizeof(v.t));
	v.t.kind = kind;
	strncpy(v.t.section, section, sizeof(v.t.section) - 1);
	v.t.pos[0] = x; v.t.pos[1] = 1.5f; v.t.pos[2] = z;
	v.t.dir[0] = 1; v.t.force = kind == kThrowGrenade ? 25.f : 20.f; v.t.vel[0] = v.t.force;
	v.t.gravity = 19.62f; v.t.air_k = kind == kThrowGrenade ? 0.f : 0.0001f;
	v.t.fuse_ms = kind == kThrowGrenade ? 2500 : 30000;
	v.t.blast_r = kind == kThrowGrenade ? 4.f : 0.f; v.t.frags_r = kind == kThrowGrenade ? 20.f : 0.f;
	v.t.object_id = 0xffff; v.t.index = index;
	for (unsigned k = 0; k <= end_index - index; ++k)
	{
		const float u = (float)((int)k < impact ? (int)k : impact) / (float)impact;
		v.f.points.push_back(V(x + 6.f * u, 1.5f * (1.f - u * u), z));
	}
	v.f.first_impact = impact; v.f.end_index = end_index; v.f.rests = true; v.f.end_pos = v.f.points.back();
	return v;
}

// The fill vertices of colour c that lie at about radius metres from centre in the ground plane.
static size_t RingVertices(const CWorldDrawList& list, Color c, const SVec& centre, float radius)
{
	size_t n = 0;
	for (int pass = 0; pass < 2; ++pass)
	{
		const std::vector<SWorldVertex>& tris = list.Tris(pass != 0);
		for (size_t i = 0; i < tris.size(); ++i)
		{
			if (tris[i].color != c) continue;
			const float dx = tris[i].x - centre.x, dz = tris[i].z - centre.z, d = sqrtf(dx * dx + dz * dz);
			if (fabsf(d - radius) < 0.1f && fabsf(tris[i].y - centre.y) < 0.2f) ++n;
		}
	}
	return n;
}

// A grenade and a bolt: each arc in its colour in both passes, the ring at the first impact, the
// grenade's blast ring at its end with its pill, the bolt's landing with its pill; the pills go
// through the label layout (inside the world, clear of each other).
static void throws_arc_rings_and_pills()
{
	CThrowPath m;
	m.throws.push_back(MakeThrow(kThrowGrenade, "grenade_f1", 100, 350, 40, 4, 20));
	m.throws.push_back(MakeThrow(kThrowBolt, "bolt", 500, 560, 30, 4, 50));
	SRig rig(&m);
	rig.frame = MakeFrame(V(10, 30, 0), V(6, 0, 35));
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	const SWorldState& s = WorldState();
	CHECK(s.throw_drawn.size() == 2);
	CHECK(rig.list.CountColor(false, kWorldGrenade) > 0 && rig.list.CountColor(true, WithAlpha(kWorldGrenade, kWorldSeeThrough)) > 0);
	CHECK(rig.list.CountColor(false, kWorldBolt) > 0 && rig.list.CountColor(true, WithAlpha(kWorldBolt, kWorldSeeThrough)) > 0);
	const SThrowView& g = m.throws[0]; const SThrowView& b = m.throws[1];
	CHECK(RingVertices(rig.list, kWorldGrenade, g.f.points[40], kWorldThrowImpactM) > 0);    // the first impact
	CHECK(RingVertices(rig.list, kWorldGrenade, g.f.end_pos, 4.f) > 0);                      // the blast radius at the end
	CHECK(RingVertices(rig.list, kWorldBolt, b.f.end_pos, kWorldThrowImpactM) > 0);         // the bolt's landing
	const STextRun* gp = FindText(log, "F1 \xB7 explodes at tick 350");
	const STextRun* bp = FindText(log, "bolt \xB7 lands at tick 560");
	CHECK(gp != 0 && bp != 0);
	if (gp) CHECK(TextUnclipped(*gp) && gp->color == kWorldGrenade);
	if (bp) CHECK(TextUnclipped(*bp) && bp->color == kWorldBolt);
	CHECK(s.throw_pills.size() == 2);
	if (s.throw_pills.size() == 2) CHECK(!BoxesMeet(s.throw_pills[0], s.throw_pills[1]));
	// An RGD-5 says so; another section is shown as it is.
	m.throws[0] = MakeThrow(kThrowGrenade, "grenade_rgd5", 100, 350, 40, 4, 20);
	m.throws[1] = MakeThrow(kThrowGrenade, "grenade_custom", 500, 750, 30, 4, 50);
	rig.ctx.Draw().SetLog(&log); log = SDrawLog();
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	CHECK(FindText(log, "RGD-5 \xB7 explodes at tick 350") != 0);
	CHECK(FindText(log, "grenade_custom \xB7 explodes at tick 750") != 0);
	// A bolt that never rests is removed when its lifetime ends (in the air or sliding on a slope), and its
	// pill names no place; a grenade that does not rest still explodes.
	m.throws[0] = MakeThrow(kThrowBolt, "bolt", 100, 350, 40, 4, 20); m.throws[0].f.rests = false;
	m.throws[1] = MakeThrow(kThrowGrenade, "grenade_f1", 500, 750, 30, 4, 50); m.throws[1].f.rests = false;
	rig.ctx.Draw().SetLog(&log); log = SDrawLog();
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	CHECK(FindText(log, "bolt \xB7 removed at tick 350") != 0 && FindText(log, "bolt \xB7 lands at tick 350") == 0);
	CHECK(FindText(log, "F1 \xB7 explodes at tick 750") != 0);
	// A flight the run's end cut names no end tick (design 2026-11-27-tas-physics-prediction, 6.2).
	m.throws[0] = MakeThrow(kThrowBolt, "bolt", 100, 350, 40, 4, 20); m.throws[0].f.rests = false; m.throws[0].f.cut = true;
	m.throws[1] = MakeThrow(kThrowGrenade, "grenade_f1", 500, 750, 30, 4, 50); m.throws[1].f.rests = false; m.throws[1].f.cut = true;
	rig.ctx.Draw().SetLog(&log); log = SDrawLog();
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	CHECK(FindText(log, "bolt \xB7 in flight at the prediction's end") != 0 && FindText(log, "bolt \xB7 removed at tick 350") == 0);
	CHECK(FindText(log, "F1 \xB7 in flight at the prediction's end") != 0);
	// A cut grenade has not exploded at its end: the small end ring, no blast ring there.
	CHECK(RingVertices(rig.list, kWorldGrenade, m.throws[1].f.end_pos, kWorldThrowImpactM) > 0);
	CHECK(RingVertices(rig.list, kWorldGrenade, m.throws[1].f.end_pos, 4.f) == 0);
	// A camera that looks away culls them.
	rig.frame = MakeFrame(V(10, 30, 0), V(6, 30, -40));
	rig.Idle();
	CHECK(WorldState().throw_drawn.empty() && rig.list.CountColor(false, kWorldGrenade) == 0);
}

// The fuse: with the playhead's sample in a grenade's flight a marker at its point there and a pill
// counting the fuse down (the fuse less the ticks flown); a bolt's marker has no count; before the
// throw's sample (the item still in hand) and after its end nothing.
static void throw_fuse_marker_follows_the_playhead()
{
	CThrowPath m;
	m.throws.push_back(MakeThrow(kThrowGrenade, "grenade_f1", 100, 350, 40, 4, 20));
	m.throws.push_back(MakeThrow(kThrowBolt, "bolt", 500, 560, 30, 4, 50));
	SRig rig(&m);
	rig.frame = MakeFrame(V(10, 30, 0), V(6, 0, 35));
	const unsigned at[5] = { 50, 120, 350, 351, 510 };
	for (int k = 0; k < 5; ++k)
	{
		m.playhead = at[k];
		SDrawLog log; rig.ctx.Draw().SetLog(&log);
		rig.Idle();
		rig.ctx.Draw().SetLog(0);
		const SWorldState& s = WorldState();
		if (k == 0 || k == 3) { CHECK(s.fuse_throw == -1); continue; }
		const int which = k == 4 ? 1 : 0;
		CHECK(s.fuse_throw == which);
		if (s.fuse_throw != which) continue;
		const SThrowView& v = m.throws[(size_t)which];
		float x, y;
		CHECK(rig.ToScreen(v.f.points[at[k] - v.t.index], x, y));
		CHECK(fabsf(s.fuse_xy[0] - x) < 1 && fabsf(s.fuse_xy[1] - y) < 1);
		CHECK(CountFillsMeeting(log, which ? kWorldBolt : kWorldGrenade, MakeRect(x - 2, y - 2, 4, 4)) > 0);
		if (k == 1) CHECK(s.fuse_text == "2.3 s" && FindText(log, "2.3 s") != 0);       // 2500 ms less 20 ticks of 10 ms
		if (k == 2) CHECK(s.fuse_text == "0.0 s" && FindText(log, "0.0 s") != 0);       // the explosion's sample
		if (k == 4) CHECK(s.fuse_text.empty());
	}
	// A bolt thrown during a grenade's fuse: both markers, the grenade's count.
	m.throws.push_back(MakeThrow(kThrowBolt, "bolt", 300, 371, 30, 8, 30));
	m.playhead = 320;
	SDrawLog log; rig.ctx.Draw().SetLog(&log);
	rig.Idle();
	rig.ctx.Draw().SetLog(0);
	CHECK(WorldState().fuse_throw == 0 && WorldState().fuse_text == "0.3 s" && FindText(log, "0.3 s") != 0);    // 2500 ms less 220 ticks
	float bx, by;
	CHECK(rig.ToScreen(m.throws[2].f.points[20], bx, by) && CountFillsMeeting(log, kWorldBolt, MakeRect(bx - 2, by - 2, 4, 4)) > 0);
}

// A throw whose sample lies beyond SimulatedTo (an older text's) is dimmed like the trail; the cache
// of a throw is its record's, not the path revision's: the same record keeps its pill's text.
static void throws_dimmed_past_simulated_to()
{
	CThrowPath m;
	m.throws.push_back(MakeThrow(kThrowGrenade, "grenade_f1", 100, 350, 40, 4, 20));
	SRig rig(&m);
	rig.frame = MakeFrame(V(10, 30, 0), V(6, 0, 35));
	m.sim_to = 50;
	rig.Idle();
	CHECK(rig.list.CountColor(false, kWorldGrenade) == 0);
	CHECK(rig.list.CountColor(false, WithAlpha(kWorldGrenade, kWorldOldAlpha)) > 0);
	m.sim_to = SIZE_MAX;
	rig.Idle();
	CHECK(rig.list.CountColor(false, kWorldGrenade) > 0 && rig.list.CountColor(false, WithAlpha(kWorldGrenade, kWorldOldAlpha)) == 0);
	// A new path revision with the same record: the throw's view stays (its pill text is not made again).
	const char* text = WorldState().throws[0].pill.c_str();
	++m.changes;
	rig.Idle();
	CHECK(WorldState().throws[0].pill.c_str() == text);
	// A changed record makes it again.
	m.throws[0].f.end_index = 340; m.throws[0].f.points.pop_back();
	rig.Idle();
	CHECK(WorldState().throws[0].pill == "F1 \xB7 explodes at tick 340");
	// Fewer throws: the views of the removed ones go.
	m.throws.clear();
	rig.Idle();
	CHECK(WorldState().throws.empty() && WorldState().throw_drawn.empty());
}

// A steady frame with throws in view copies their flights into memory it already has.
static void steady_frame_with_throws_allocates_next_to_nothing()
{
	CThrowPath m;
	m.throws.push_back(MakeThrow(kThrowGrenade, "grenade_f1", 100, 350, 40, 4, 20));
	m.throws.push_back(MakeThrow(kThrowBolt, "bolt", 500, 560, 30, 4, 50));
	m.playhead = 120;
	SRig rig(&m);
	rig.frame = MakeFrame(V(10, 30, 0), V(6, 0, 35));
	rig.Idle(); rig.Idle();
	size_t worst = 0;
	for (int k = 0; k < 3; ++k) { rig.Idle(); if (rig.world_allocations > worst) worst = rig.world_allocations; }
	printf("  heap allocations of a steady frame with two throws: %u\n", (unsigned)worst);
	CHECK(WorldState().throw_drawn.size() == 2);
	CHECK(worst <= 50);
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("ctrl_fine_move_tenths_and_read_only", ctrl_fine_move_tenths_and_read_only);
	run("editor_keys_without_case", editor_keys_without_case);
	run("trail_colours_and_passes", trail_colours_and_passes);
	run("discs_numbers_and_jump_pill", discs_numbers_and_jump_pill);
	run("gate_state_colours", gate_state_colours);
	run("ghost_tooltip_texts", ghost_tooltip_texts);
	run("level_changer_label_above_its_box", level_changer_label_above_its_box);
	run("level_changer_label_is_the_statistics_time", level_changer_label_is_the_statistics_time);
	run("level_changer_boxes_drawn_as_the_game_tests_them", level_changer_boxes_drawn_as_the_game_tests_them);
	run("level_changer_sphere_drawn_as_a_sphere", level_changer_sphere_drawn_as_a_sphere);
	run("level_changer_contact_and_label_by_nearest_shape", level_changer_contact_and_label_by_nearest_shape);
	run("tick_dots_when_close", tick_dots_when_close);
	run("gate_move_handle_clear_of_disc", gate_move_handle_clear_of_disc);
	run("ten_rows_on_one_spot_are_one_disc", ten_rows_on_one_spot_are_one_disc);
	run("three_rows_on_one_spot_side_by_side", three_rows_on_one_spot_side_by_side);
	run("frame_cost_independent_of_path_length", frame_cost_independent_of_path_length);
	run("growing_live_path_is_indexed_by_appending", growing_live_path_is_indexed_by_appending);
	run("changing_path_costs_one_pass", changing_path_costs_one_pass);
	run("steady_frame_allocates_next_to_nothing", steady_frame_allocates_next_to_nothing);
	run("many_jumps_steady_frame", many_jumps_steady_frame);
	run("stale_gate_item_sends_nothing", stale_gate_item_sends_nothing);
	run("world_yaw_drag_writes_three_decimals", world_yaw_drag_writes_three_decimals);
	run("selected_gate_tag_and_badges_clear", selected_gate_tag_and_badges_clear);
	run("new_live_run_from_the_same_start", new_live_run_from_the_same_start);
	run("room_around_a_selected_gate", room_around_a_selected_gate);
	run("drop_over_a_popup_is_not_placed", drop_over_a_popup_is_not_placed);
	run("ruler_measures_two_points", ruler_measures_two_points);
	run("real_palette_drop_is_placed", real_palette_drop_is_placed);
	run("drop_in_mid_air_goes_into_the_jump", drop_in_mid_air_goes_into_the_jump);
	run("place_at_tick_inside_a_jump_and_on_gates", place_at_tick_inside_a_jump_and_on_gates);
	run("crouch_dropped_in_the_air_is_one_undo_step", crouch_dropped_in_the_air_is_one_undo_step);
	run("place_at_tick_past_a_stopped_run_says_so", place_at_tick_past_a_stopped_run_says_so);
	run("place_inside_a_plain_timer_keeps_the_timing", place_inside_a_plain_timer_keeps_the_timing);
	run("a_placed_element_counts_a_wait_in_physics_steps", a_placed_element_counts_a_wait_in_physics_steps);
	run("place_in_the_wait_after_landing_keeps_the_timing", place_in_the_wait_after_landing_keeps_the_timing);
	run("a_jump_too_short_for_a_wait_refuses_it", a_jump_too_short_for_a_wait_refuses_it);
	run("a_trigger_wait_in_a_plain_timer_moves_nothing_but_its_own_tick", a_trigger_wait_in_a_plain_timer_moves_nothing_but_its_own_tick);
	run("place_inside_a_millisecond_timer_keeps_the_timing", place_inside_a_millisecond_timer_keeps_the_timing);
	run("place_in_a_millisecond_wait_after_landing_keeps_the_timing", place_in_a_millisecond_wait_after_landing_keeps_the_timing);
	run("taking_a_split_gate_out_gives_the_ticks_back", taking_a_split_gate_out_gives_the_ticks_back);
	run("place_at_tick_waits_for_the_simulation", place_at_tick_waits_for_the_simulation);
	run("place_at_tick_past_the_front", place_at_tick_past_the_front);
	run("taking_a_gate_out_waits_for_its_ticks", taking_a_gate_out_waits_for_its_ticks);
	run("thinned_trail_keeps_wall_ticks", thinned_trail_keeps_wall_ticks);
	run("compare_trail_strides_like_the_main_trail", compare_trail_strides_like_the_main_trail);
	run("flow_phase_adds_speed_times_time", flow_phase_adds_speed_times_time);
	run("closest_sample_picks_within_pixels", closest_sample_picks_within_pixels);
	run("tangent_yaw_of_straight_path", tangent_yaw_of_straight_path);
	run("trail_budget_and_empty_path", trail_budget_and_empty_path);
	run("gate_move_ground_snap", gate_move_ground_snap);
	run("gate_move_path_snap_turns_across_path", gate_move_path_snap_turns_across_path);
	run("gate_move_path_snap_yaw_in_tenths", gate_move_path_snap_yaw_in_tenths);
	run("gizmo_snaps_only_what_it_moves", gizmo_snaps_only_what_it_moves);
	run("handle_drag_keeps_the_camera_of_its_press", handle_drag_keeps_the_camera_of_its_press);
	run("world_dial_drag_changes_yaw", world_dial_drag_changes_yaw);
	run("a_drag_in_the_world_reads_the_path_it_began_on", a_drag_in_the_world_reads_the_path_it_began_on);
	run("face_handles_keep_the_offset_of_the_press", face_handles_keep_the_offset_of_the_press);
	run("alt_drag_turns_yaw", alt_drag_turns_yaw);
	run("alt_drag_on_the_row_before_a_jump_sets_one_yaw", alt_drag_on_the_row_before_a_jump_sets_one_yaw);
	run("click_selects_node_by_disc", click_selects_node_by_disc);
	run("drop_element_inserts_gate_node", drop_element_inserts_gate_node);
	run("drop_beside_the_trail_snaps_to_the_path", drop_beside_the_trail_snaps_to_the_path);
	run("drop_snaps_only_onto_a_path_that_moves", drop_snaps_only_onto_a_path_that_moves);
	run("a_volume_face_that_would_cover_the_view_is_outlined", a_volume_face_that_would_cover_the_view_is_outlined);
	run("armed_click_places_and_disarms", armed_click_places_and_disarms);
	run("timer_dropped_on_trail_resolves_on_that_tick", timer_dropped_on_trail_resolves_on_that_tick);
	run("drop_without_path_faces_actor", drop_without_path_faces_actor);
	run("ghost_at_playhead_when_actor_is_elsewhere", ghost_at_playhead_when_actor_is_elsewhere);
	run("ghost_at_playhead_when_level_hides_actor", ghost_at_playhead_when_level_hides_actor);
	run("badges_reflect_node_items", badges_reflect_node_items);
	run("flow_dash_darkens_on_a_light_run", flow_dash_darkens_on_a_light_run);
	run("selected_stretch_glows", selected_stretch_glows);
	run("selected_disc_hover_ring_and_hollow_badge", selected_disc_hover_ring_and_hollow_badge);
	run("growing_live_run_copies_no_changer", growing_live_run_copies_no_changer);
	run("dial_tag_where_the_keep_out_says", dial_tag_where_the_keep_out_says);
	run("next_jump_pill_leads", next_jump_pill_leads);
	run("pushed_badges_stay_inside_with_a_leader", pushed_badges_stay_inside_with_a_leader);
	run("throws_arc_rings_and_pills", throws_arc_rings_and_pills);
	run("throw_fuse_marker_follows_the_playhead", throw_fuse_marker_follows_the_playhead);
	run("throws_dimmed_past_simulated_to", throws_dimmed_past_simulated_to);
	run("steady_frame_with_throws_allocates_next_to_nothing", steady_frame_with_throws_allocates_next_to_nothing);
	return finish();
}
