// Preview pages of the world layer (spec 11.4, 11.7, 12, X5, X7, X8, X13): the demo script's path
// drawn into a stand-in level (a ground grid and two walls, rendered with a depth buffer at twice
// the size and brought down for smooth edges), with every panel drawn for real over it.
//   world_free    free camera behind the start, the pointer on the trail at tick 590 (ghost and tooltip)
//   world_follow  the follow camera behind the actor at the playhead, playing (flowing dashes)
//   world_top     the top camera over the whole route, the first strafe jump selected
//   world_gizmo   the gate of tick 401 selected: its handles and the world dial
//   world_drag    a Gate tile dragged from the palette over the trail: the ghost gate
//   world_volume_beside / world_volume_far   a 4 x 18 x 72 m volume (Q7 of play test 2): seen from 1 m beside
//                 it only its outline is drawn; from 60 m away its faces are filled
#define _CRT_SECURE_NO_WARNINGS
#include <string.h>
#include <math.h>
#include "panels_common.h"
#include "ui/TasEdPanels.h"
#include "ui/TasEdWorldLayer.h"
#include "core/TasEdCamera.h"

namespace {

using namespace tased;
using namespace tas_preview;

enum ECam { eCamFree, eCamFollow, eCamTop, eCamGizmo, eCamBeside, eCamFar };
enum ESelect { eSelNone, eSelGate, eSelJump };
struct SPage { ECam cam; ESelect select; int hover_tick; bool playing; int drag_element; int drag_tick; };

const Color kSceneSky = 0xFF1C2229, kSceneGround = 0xFF262B27, kSceneGrid = 0xFF313832, kSceneWall = 0xFF2E343B, kSceneWallSide = 0xFF252A30;

SVec V(float x, float y, float z) { SVec v = { x, y, z }; return v; }

SCameraPose Looking(const SVec& eye, const SVec& target)
{
	const SVec d = Normalize(Sub(target, eye));
	SCameraPose p;
	p.position = eye; p.yaw = atan2f(d.x, d.z); p.pitch = -asinf(d.y); p.fov_deg = 90;
	return p;
}

void Box(CWorldDrawList& out, const SVec& lo, const SVec& hi, Color top, Color side)
{
	const SVec k[8] = { V(lo.x, lo.y, lo.z), V(hi.x, lo.y, lo.z), V(hi.x, hi.y, lo.z), V(lo.x, hi.y, lo.z), V(lo.x, lo.y, hi.z), V(hi.x, lo.y, hi.z), V(hi.x, hi.y, hi.z), V(lo.x, hi.y, hi.z) };
	out.Quad(false, k[0], k[1], k[2], k[3], side); out.Quad(false, k[4], k[5], k[6], k[7], side);
	out.Quad(false, k[0], k[4], k[7], k[3], top); out.Quad(false, k[1], k[5], k[6], k[2], top);
	out.Quad(false, k[3], k[2], k[6], k[7], Mix(top, kWhite, 0.04f));
}

// The stand-in level: tiles of ground with a grid, two walls next to the route.
void Scene(CWorldDrawList& out)
{
	const float tile = 2, line = 0.04f;
	for (float x = -70; x < 50; x += tile)
		for (float z = -40; z < 110; z += tile)
		{
			out.Quad(false, V(x, 0, z), V(x + tile, 0, z), V(x + tile, 0, z + tile), V(x, 0, z + tile), kSceneGround);
			if (fmodf(x + 70, 4) == 0) out.Quad(false, V(x, 0, z), V(x + line, 0, z), V(x + line, 0, z + tile), V(x, 0, z + tile), kSceneGrid);
			if (fmodf(z + 40, 4) == 0) out.Quad(false, V(x, 0, z), V(x + tile, 0, z), V(x + tile, 0, z + line), V(x, 0, z + line), kSceneGrid);
		}
	Box(out, V(-9, 0, 24), V(-5, 3.5f, 25.5f), kSceneWall, kSceneWallSide);
	Box(out, V(-24, 0, 36), V(-21, 2.5f, 44), kSceneWall, kSceneWallSide);
}

void Render(SCanvas& c, const SPage& page)
{
	ResetPanelState(); ResetWorldState();
	CFakeModel model;
	CFakeWorld world;
	model.Seek(page.cam == eCamFollow ? 560 : 412);
	if (page.playing) model.Play(1);
	// world_free (the free camera with the hover at 590): a verified path, for the trail's thin green
	// edge beside its pale core and the green VERIFIED chip beside the neutral Verify button.
	if (page.cam == eCamFree && page.hover_tick == 590 && page.drag_element < 0) model.Verify();
	SViewState view; DefaultViewState(view);
	if (page.cam == eCamBeside || page.cam == eCamFar)
	{
		// The volume: the demo's last gate made 4 x 18 x 72 m (a level changer's box), standing on the ground.
		int gate = -1;
		for (size_t i = 0; i < model.Document().items.size(); ++i)
		{
			const SItem& it = model.Document().items[i];
			if (model.Document().lines[it.line].raw.compare(it.begin, 5, "zone(") == 0) gate = (int)i;
		}
		if (gate >= 0) model.Apply(MakeEdit(eEditSetItem, gate, 0, 0, 0.f, "zone(20, 9, 40 | 2, 9, 36, 0, 0)"));
	}
	std::vector<SNodeView> nodes;
	BuildNodeViews(model, nodes);
	for (size_t i = 0; i < nodes.size(); ++i)
	{
		const SNodeView& v = nodes[i];
		if (page.select == eSelGate && !v.is_jump && v.title == "Gate" && v.detail.find("-35") != std::string::npos) view.selected_nodes.push_back(v.node);
		if (page.select == eSelJump && v.is_jump && v.strafed && view.selected_nodes.empty()) view.selected_nodes.push_back(v.node);
	}
	SPanelRects r;
	LayoutPanels((float)c.width, (float)c.height, c.scale, view, !view.selected_nodes.empty(), r);

	// The camera.
	const float aspect = (float)c.width / c.height;
	CEditorCamera camera;
	camera.SetAspect(aspect);
	const SSample& actor = model.Sample(model.Playhead());
	SCameraInput none; memset(&none, 0, sizeof(none)); none.dt = 1.f / 60;
	switch (page.cam)
	{
	case eCamFree: camera.SetPose(Looking(V(4, 8, -12), V(-10, 0, 26))); break;
	case eCamBeside: camera.SetPose(Looking(V(23, 3, 40), V(10, 3, 40))); break;
	case eCamFar: camera.SetPose(Looking(V(82, 6, 40), V(10, 6, 40))); break;
	case eCamGizmo: camera.SetPose(Looking(V(-10, 6.5f, 8), V(-17.5f, 0.3f, 18.5f))); break;
	case eCamFollow:
		camera.Reset(V(actor.pos[0], actor.pos[1], actor.pos[2]), actor.yaw);
		camera.Update(eCameraFollow, none, V(actor.pos[0], actor.pos[1], actor.pos[2]), actor.yaw, actor.pitch, V(0, 0, 0));
		break;
	case eCamTop:
		for (int i = 0; i < 30; ++i) { if (i == 0) camera.Focus(V(-9, 0, 30), 34); camera.Update(eCameraTop, none, V(actor.pos[0], actor.pos[1], actor.pos[2]), actor.yaw, actor.pitch, V(-9, 0, 30)); }
		break;
	}
	SVec dir, up, right;
	camera.Vectors(dir, up, right);
	SWorldFrame frame;
	frame.view = LookTo(camera.Pose().position, dir, up);
	frame.proj = Perspective(VerticalFovDeg(camera.Pose().fov_deg, aspect), aspect, 0.1f, 1000);
	frame.eye = camera.Pose().position; frame.right = right; frame.up = up;
	frame.screen_w = (float)c.width; frame.screen_h = (float)c.height;
	frame.world_rect = r.world;
	const SMat4 vp = Mul(frame.view, frame.proj);

	// The pointer: on the trail at a tick, or over the world for a drop.
	float mouse_x = -100, mouse_y = -100;
	const int point_tick = page.drag_element >= 0 ? page.drag_tick : page.hover_tick;
	if (point_tick >= 0)
	{
		float d;
		const SSample& s = model.Sample((size_t)point_tick);
		Project(vp, V(s.pos[0], s.pos[1], s.pos[2]), frame.screen_w, frame.screen_h, mouse_x, mouse_y, d);
	}

	CContext ctx;
	CWorldDrawList list;
	SDragPayload drag = { page.drag_element >= 0, page.drag_element, mouse_x - c.P(300), mouse_y + c.P(300) };
	SDragPayload palette_drag = { false, -1, 0, 0 };
	const double times[4] = { 10, 10.1, 10.2, 10.3 };
	for (int k = 0; k < 4; ++k)
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.time = times[k];
		in.screen_w = (float)c.width; in.screen_h = (float)c.height; in.scale = c.scale;
		in.mouse_valid = mouse_x > 0; in.mouse_x = mouse_x; in.mouse_y = mouse_y;
		if (drag.active) in.down[0] = true;
		ctx.BeginFrame(in, c.atlas);
		SFrameContext f = { &ctx, &model, &view, &nodes };
		list.Clear();
		SWorldResult result;
		BuildWorld(f, frame, world, drag, list, result);
		TopBar(f, r.top_bar);
		int from, to, clicked;
		OutlinePanel(f, r.outline, from, to);
		STimelineResult timeline;
		TimelinePanel(f, r.timeline, timeline);
		PalettePanel(f, r.palette, palette_drag, clicked);
		InspectorPanel(f, r.inspector, 0);
		Tooltips(ctx);
		ctx.EndFrame();
	}

	// The world: the scene writes depth; the editor's depth-tested pass, then its see-through pass.
	const int factor = 2;
	SSoftWorld pic;
	SoftWorldBegin(pic, c.width * factor, c.height * factor, kSceneSky);
	CWorldDrawList scene;
	Scene(scene);
	SoftWorldPass(pic, scene, false, vp, true);
	SoftWorldPass(pic, list, false, vp, false);
	SoftWorldPass(pic, list, true, vp, false);
	SoftWorldResolve(pic, c.width, c.height, c.pixels);
	printf("world: %u 3D vertices (trail %u), %u 2D vertices\n", (unsigned)list.VertexCount(), (unsigned)WorldState().trail_vertices, (unsigned)ctx.Draw().Vertices().size());
	SoftDraw(ctx.Draw(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(ctx.Overlay(), *c.atlas, c.width, c.height, c.pixels);
	if (drag.active)
	{
		// The tile below and right of the pointer, fainter over the world, as the palette draws a drag.
		CDrawList ghost(c.atlas);
		const SRect tile = MakeRect(mouse_x + c.P(kTileGhostOffset), mouse_y + c.P(kTileGhostOffset), c.P(kTileW), c.P(kTileH));
		const float a = kTileGhostWorldAlpha;
		ghost.RoundRect(tile, c.P(kRadiusWidget), WithAlpha(kPanelFill, kTileGhostAlpha * a));
		ghost.RoundRect(tile, c.P(kRadiusWidget), WithAlpha(kCatTrigger, kTileFill * a));
		ghost.RoundRectLine(tile, c.P(kRadiusWidget), 1, WithAlpha(kCatTrigger, kTileLine * a));
		ghost.Icon(eIconGate, (tile.x0 + tile.x1) * 0.5f, tile.y0 + c.P(22), c.P(kIconPx), WithAlpha(kCatTrigger, a));
		ghost.TextIn(eFontSmall, MakeRect(tile.x0, tile.y0 + c.P(36), Width(tile), c.P(20)), 0, 0, WithAlpha(kText, a), "Gate");
		SoftDraw(ghost, *c.atlas, c.width, c.height, c.pixels);
	}
}

void Page(SCanvas& c, ECam cam, ESelect select, int hover_tick, bool playing, int drag_element, int drag_tick)
{
	const SPage page = { cam, select, hover_tick, playing, drag_element, drag_tick };
	Render(c, page);
}

}   // namespace

TAS_PREVIEW_PAGE(world_free) { Page(c, eCamFree, eSelNone, 590, false, -1, -1); }
TAS_PREVIEW_PAGE(world_follow) { Page(c, eCamFollow, eSelNone, -1, true, -1, -1); }
TAS_PREVIEW_PAGE(world_top) { Page(c, eCamTop, eSelJump, -1, false, -1, -1); }
TAS_PREVIEW_PAGE(world_gizmo) { Page(c, eCamGizmo, eSelGate, -1, false, -1, -1); }
TAS_PREVIEW_PAGE(world_drag) { Page(c, eCamFree, eSelNone, -1, false, eElGate, 300); }
TAS_PREVIEW_PAGE(world_volume_beside) { Page(c, eCamBeside, eSelNone, -1, false, -1, -1); }
TAS_PREVIEW_PAGE(world_volume_far) { Page(c, eCamFar, eSelNone, -1, false, -1, -1); }
