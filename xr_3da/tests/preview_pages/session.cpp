// Preview pages of the editor shell (Task 9): the whole screen as CEditorShell draws it, run frame by
// frame over the fake model with the real font, the world rendered over a stand-in level.
//   session_full            everything visible: the demo at tick 412, the gate of tick 402 selected,
//                           a free camera over the route, the pointer on the trail, two toasts
//   session_first_person    the first-person camera: the top bar and the timeline only
//   session_panels_hidden   Tab: everything but the top bar hidden
//   ideal_01 .. ideal_08    the ideal session of tas_shell_test.cpp, one image after each step
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include "panels_common.h"
#include "ui/TasEdShell.h"
#include "../tas_shell_driver.h"

namespace {

using namespace tased;
using namespace tas_preview;
using namespace tas_shell;

const Color kSceneSky = 0xFF1C2229, kSceneGround = 0xFF262B27, kSceneGrid = 0xFF313832, kSceneWall = 0xFF2E343B, kSceneWallSide = 0xFF252A30;

SVec V(float x, float y, float z) { SVec v = { x, y, z }; return v; }

void Box(CWorldDrawList& out, const SVec& lo, const SVec& hi, Color top, Color side)
{
	const SVec k[8] = { V(lo.x, lo.y, lo.z), V(hi.x, lo.y, lo.z), V(hi.x, hi.y, lo.z), V(lo.x, hi.y, lo.z), V(lo.x, lo.y, hi.z), V(hi.x, lo.y, hi.z), V(hi.x, hi.y, hi.z), V(lo.x, hi.y, hi.z) };
	out.Quad(false, k[0], k[1], k[2], k[3], side); out.Quad(false, k[4], k[5], k[6], k[7], side);
	out.Quad(false, k[0], k[4], k[7], k[3], top); out.Quad(false, k[1], k[5], k[6], k[2], top);
	out.Quad(false, k[3], k[2], k[6], k[7], Mix(top, kWhite, 0.04f));
}

// The stand-in level: tiles of ground with a grid, a few walls next to the route.
void Scene(CWorldDrawList& out)
{
	const float tile = 2, line = 0.04f;
	for (float x = -80; x < 50; x += tile)
		for (float z = -40; z < 120; z += tile)
		{
			out.Quad(false, V(x, 0, z), V(x + tile, 0, z), V(x + tile, 0, z + tile), V(x, 0, z + tile), kSceneGround);
			if (fmodf(x + 80, 4) == 0) out.Quad(false, V(x, 0, z), V(x + line, 0, z), V(x + line, 0, z + tile), V(x, 0, z + tile), kSceneGrid);
			if (fmodf(z + 40, 4) == 0) out.Quad(false, V(x, 0, z), V(x + tile, 0, z), V(x + tile, 0, z + line), V(x, 0, z + line), kSceneGrid);
		}
	Box(out, V(-9, 0, 24), V(-5, 3.5f, 25.5f), kSceneWall, kSceneWallSide);
	Box(out, V(-24, 0, 36), V(-21, 2.5f, 44), kSceneWall, kSceneWallSide);
	Box(out, V(4, 0, 10), V(7, 4.5f, 16), kSceneWall, kSceneWallSide);
}

SCameraPose Looking(const SVec& eye, const SVec& target)
{
	const SVec d = Normalize(Sub(target, eye));
	SCameraPose p;
	p.position = eye; p.yaw = atan2f(d.x, d.z); p.pitch = -asinf(d.y); p.fov_deg = 90;
	return p;
}

// What the shell drew in its last frame, over the stand-in level.
void Picture(SCanvas& c, SDriver& d)
{
	SWorldFrame fr; d.shell.WorldFrame(fr);
	const SMat4 vp = Mul(fr.view, fr.proj);
	const int factor = 2;
	SSoftWorld pic;
	SoftWorldBegin(pic, c.width * factor, c.height * factor, kSceneSky);
	CWorldDrawList scene;
	Scene(scene);
	SoftWorldPass(pic, scene, false, vp, true);
	if (!d.out.hide_overlays)
	{
		// The editor's own 3D overlays are scissored to the world's rectangle (the panels' glass shows
		// the game world, not the editor's marks); the game's renderer does the same.
		SSoftWorld marks = pic;
		SoftWorldPass(marks, d.shell.Draw3D(), false, vp, false);
		SoftWorldPass(marks, d.shell.Draw3D(), true, vp, false);
		const int x0 = (int)fr.world_rect.x0 * factor, y0 = (int)fr.world_rect.y0 * factor, x1 = (int)fr.world_rect.x1 * factor, y1 = (int)fr.world_rect.y1 * factor;
		for (int y = y0 > 0 ? y0 : 0; y < y1 && y < pic.height; ++y)
			for (int x = x0 > 0 ? x0 : 0; x < x1 && x < pic.width; ++x) pic.pixels[(size_t)y * pic.width + x] = marks.pixels[(size_t)y * pic.width + x];
	}
	SoftWorldResolve(pic, c.width, c.height, c.pixels);
	SoftDraw(d.shell.Draw2D(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(d.shell.DrawOverlay(), *c.atlas, c.width, c.height, c.pixels);
	printf("session: %u 3D vertices, %u 2D vertices, %u overlay vertices\n", (unsigned)d.shell.Draw3D().VertexCount(), (unsigned)d.shell.Draw2D().Vertices().size(), (unsigned)d.shell.DrawOverlay().Vertices().size());
}

enum EMode { eFull, eFirstPerson, eHidden };

void Session(SCanvas& c, EMode mode)
{
	ResetPanelState(); ResetWorldState();
	CFakeModel model;
	SDriver d(&model, c.atlas, (float)c.width, (float)c.height);
	d.logging = false;
	model.Seek(412);
	d.Idle(80);                                                  // the opening glide is over
	const int gate = d.RowNodeWith("Gate", "-35");
	d.shell.View().selected_nodes.assign(1, gate);
	if (mode == eFirstPerson) d.shell.View().camera = eCameraFirstPerson;
	else
	{
		d.shell.View().camera = eCameraFree;
		d.shell.Camera().SetPose(Looking(V(0, 8, -4), V(-13, 0, 25)));
	}
	if (mode == eHidden) d.shell.View().panels_hidden = true;
	d.Idle(3);
	model.PushToast("Path updated from tick 402 in 0.21 s", 0);
	model.PushToast("Saved bar_route_a", 0);
	// The pointer on the trail at tick 590 (ghost and tooltip), still for a moment.
	float x = d.w * 0.5f, y = d.h * 0.5f;
	if (mode != eFirstPerson && model.SampleCount() > 590) d.ScreenOf(model.Sample(590).pos, x, y);
	d.MoveTo(x, y);
	d.Idle(30);
	Picture(c, d);
}

// The statistics drawer (plan 3 Task 2) over the session: the demo with two splits at ticks 300
// and 600, at tick 412, the drawer open on a tab. compare: the project bar_route_b (5 % faster) is
// compared, and a snapshot was taken. play: the session plays at tick 520, so the compared path's
// ghost runs beside the actor; the camera looks at the route from above its middle.
void Stats(SCanvas& c, int tab, bool compare, bool play)
{
	ResetPanelState(); ResetWorldState();
	CFakeModel model;
	for (int k = 0; k < 2; ++k)
	{
		const SSample& s = model.Sample(k == 0 ? 300 : 600);
		char text[160];
		snprintf(text, sizeof(text), "split_%d=zone(%.3f, %.3f, %.3f | 0.3, 1.2, 1.5, %.1f, 0)", k + 1, s.pos[0], s.pos[1] + 1.1f, s.pos[2], -atan2f(s.vel[0], s.vel[2]) * 57.2958f);
		model.Apply(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, text));
	}
	model.Apply(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, "reference_path=0,0,0 | -9,0,10 | -20,0,24 | -30,0,40"));
	SDriver d(&model, c.atlas, (float)c.width, (float)c.height);
	d.logging = false;
	model.Seek(play ? 520 : 412);
	d.Idle(80);
	d.shell.View().show_stats = true;
	PanelState().st_tab = tab;
	if (tab == eStatsJumps) { for (size_t i = 0; i < d.shell.Rows().size(); ++i) if (d.shell.Rows()[i].is_jump && d.shell.Rows()[i].strafed) { d.shell.View().selected_nodes.assign(1, d.shell.Rows()[i].node); break; } }
	if (compare)
	{
		model.CompareLoad("bar_route_b", 0);
		CPath snap;
		for (size_t i = 0; i < model.SampleCount(); ++i) snap.Push(model.Sample(i));
		PanelState().st_snapshots.push_back(snap);
		char snap_name[64];          // the drawer's own name: the path's finish at 100 ticks a second
		if (model.FinishTick() >= 0) snprintf(snap_name, sizeof(snap_name), "Snapshot 1 \x95 %.2f s", model.FinishTick() * 0.01);
		else snprintf(snap_name, sizeof(snap_name), "Snapshot 1 \x95 no end");
		PanelState().st_snapshot_names.push_back(snap_name);
		PanelState().st_snapshot_hashes.push_back(model.StartHash());
		PanelState().st_snapshot_finishes.push_back(model.FinishTick());
	}
	d.shell.View().camera = eCameraFree;
	d.shell.Camera().SetPose(play ? Looking(V(6, 16, 0), V(-14, 0, 30)) : Looking(V(0, 8, -4), V(-13, 0, 25)));
	d.shell.View().timeline_first_tick = 0; d.shell.View().timeline_ticks_visible = (float)model.SampleCount();
	if (play) model.Play(1);
	d.MoveTo(d.w - 40, d.h * 0.4f);
	d.Idle(30);
	Picture(c, d);
}

void Ideal(SCanvas& c, int last_step)
{
	ResetPanelState(); ResetWorldState();
	CFakeModel model;
	SDriver d(&model, c.atlas, (float)c.width, (float)c.height);
	std::string why;
	for (int step = 1; step <= last_step; ++step)
		if (!IdealStep(d, step, why)) { printf("ideal step %d: %s\n", step, why.c_str()); break; }
	Picture(c, d);
}

}   // namespace

TAS_PREVIEW_PAGE(session_full) { Session(c, eFull); }
TAS_PREVIEW_PAGE(session_first_person) { Session(c, eFirstPerson); }
TAS_PREVIEW_PAGE(session_panels_hidden) { Session(c, eHidden); }
TAS_PREVIEW_PAGE(stats_summary) { Stats(c, eStatsSummary, false, false); }
TAS_PREVIEW_PAGE(stats_jumps) { Stats(c, eStatsJumps, false, false); }
TAS_PREVIEW_PAGE(stats_compare) { Stats(c, eStatsCompare, true, false); }
TAS_PREVIEW_PAGE(session_compare) { Stats(c, eStatsCompare, true, true); }
TAS_PREVIEW_PAGE(ideal_01) { Ideal(c, 1); }

TAS_PREVIEW_PAGE(ideal_02) { Ideal(c, 2); }
TAS_PREVIEW_PAGE(ideal_03) { Ideal(c, 3); }
TAS_PREVIEW_PAGE(ideal_04) { Ideal(c, 4); }
TAS_PREVIEW_PAGE(ideal_05) { Ideal(c, 5); }
TAS_PREVIEW_PAGE(ideal_06) { Ideal(c, 6); }
TAS_PREVIEW_PAGE(ideal_07) { Ideal(c, 7); }
TAS_PREVIEW_PAGE(ideal_08) { Ideal(c, 8); }
