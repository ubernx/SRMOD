// Preview pages of the notices with their reasons (plan 3 Task 24, spec W6, 12, X6): the demo script's
// path with notices of the fake model's frozen world (a near character at tick 200, a character contact
// at tick 300 and at tick 500), the horizon of a stall at tick 640 and a strafed jump the bot did not
// steer, drawn into the stand-in level of the world pages with every panel over it.
//   notices_world      free camera over the route, the node in force at tick 300 selected (the
//                      inspector names the reason), the pointer on the mark of tick 500 (its tooltip)
//   notices_timeline   the same, the pointer on the timeline's mark of tick 300 (its tooltip)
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

const Color kSceneSky = 0xFF1C2229, kSceneGround = 0xFF262B27, kSceneGrid = 0xFF313832;

SVec V(float x, float y, float z) { SVec v = { x, y, z }; return v; }

// The demo with the notices, the stall and a bot that never steers.
class CNoticesModel : public CFakeModel {
public:
	CNoticesModel()
	{
		notice_at.push_back(std::make_pair(200u, kNoticeNearCharacter));
		notice_at.push_back(std::make_pair(300u, kNoticeCharacterContact));
		notice_at.push_back(std::make_pair(500u, kNoticeCharacterContact | kNoticeNearCharacter));
		bot_never_steers = true;
		wishful_mask = 0;                        // no movement key held: the badge "bot idle: no key"
		Load(FakeDemoScript());
	}
	virtual void Status(SStatusView& out) const
	{
		CFakeModel::Status(out);
		out.status = eStatusPredictedTo; out.horizon = eHorizonStall; out.tick = 640; out.reason = "wait 'waitPH(100)' did not resolve";
	}
};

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
}

void Render(SCanvas& c, bool timeline_hover)
{
	ResetPanelState(); ResetWorldState();
	CNoticesModel model;
	CFakeWorld world;
	model.Seek(330);
	SViewState view; DefaultViewState(view);
	view.timeline_first_tick = 0; view.timeline_ticks_visible = 700;
	std::vector<SNodeView> nodes;
	BuildNodeViews(model, nodes);
	for (size_t i = 0; i < nodes.size(); ++i)
	{
		int next = 1 << 30;
		for (size_t k = i + 1; k < nodes.size(); ++k) if (nodes[k].reached && nodes[k].tick > nodes[i].tick) { next = nodes[k].tick; break; }
		if (nodes[i].reached && nodes[i].tick <= 300 && 300 < next) { view.selected_nodes.push_back(nodes[i].node); break; }
	}
	SPanelRects r;
	LayoutPanels((float)c.width, (float)c.height, c.scale, view, !view.selected_nodes.empty(), r);

	const float aspect = (float)c.width / c.height;
	CEditorCamera camera;
	camera.SetAspect(aspect);
	{
		const SVec eye = V(12, 30, -20), target = V(-12, 0, 32);
		const SVec d = Normalize(Sub(target, eye));
		SCameraPose p; p.position = eye; p.yaw = atan2f(d.x, d.z); p.pitch = -asinf(d.y); p.fov_deg = 90;
		camera.SetPose(p);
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

	float mouse_x = -100, mouse_y = -100;
	if (timeline_hover)
	{
		const STimelineMap map = TimelineMapOf(r.timeline, c.scale, view);
		mouse_x = floorf(TickToX(map, 300.f)) + 0.5f; mouse_y = r.timeline.y0 + c.P(kTimelineRulerH) + c.P(2);
	}
	else
	{
		float d;
		const SSample& s = model.Sample(500);
		Project(vp, V(s.pos[0], s.pos[1], s.pos[2]), frame.screen_w, frame.screen_h, mouse_x, mouse_y, d);
	}

	CContext ctx;
	CWorldDrawList list;
	SDragPayload drag = { false, -1, 0, 0 };
	for (int k = 0; k < 12; ++k)            // long enough for the tooltip's delay
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.time = 10 + 0.1 * k;
		in.screen_w = (float)c.width; in.screen_h = (float)c.height; in.scale = c.scale;
		in.mouse_valid = true; in.mouse_x = mouse_x; in.mouse_y = mouse_y;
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
		PalettePanel(f, r.palette, drag, clicked);
		InspectorPanel(f, r.inspector, 0);
		Tooltips(ctx);
		ctx.EndFrame();
	}

	const int factor = 2;
	SSoftWorld pic;
	SoftWorldBegin(pic, c.width * factor, c.height * factor, kSceneSky);
	CWorldDrawList scene;
	Scene(scene);
	SoftWorldPass(pic, scene, false, vp, true);
	SoftWorldPass(pic, list, false, vp, false);
	SoftWorldPass(pic, list, true, vp, false);
	SoftWorldResolve(pic, c.width, c.height, c.pixels);
	printf("notices: %u marks, %u drawn, horizon at %d\n", (unsigned)WorldState().notice_marks.size(), (unsigned)WorldState().notice_drawn.size(), WorldState().horizon_drawn_tick);
	SoftDraw(ctx.Draw(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(ctx.Overlay(), *c.atlas, c.width, c.height, c.pixels);
}

}   // namespace

TAS_PREVIEW_PAGE(notices_world) { Render(c, false); }
TAS_PREVIEW_PAGE(notices_timeline) { Render(c, true); }
