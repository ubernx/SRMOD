// Definitions of the gizmos of TasEdWorldLayer.h (spec 11.4, X7): the handles of a selected gate
// (move, vertical, yaw ring, faces for length, height and width), the world dial of a row's yaw,
// and the Alt drag that turns the selected row's yaw anywhere in the world. Compiled once per
// program, after TasEdWorldLayer.inl.

#include <math.h>
#include <stdio.h>
#include "TasEdWorldLayer.h"

namespace tased {

namespace gizmo_detail {

using namespace ui;
using world_detail::V;
using world_detail::Up;

// Where the handles of a gate are, in the world.
struct SGatePoints { SVec foot, top, lift, turn, face[4]; float ring; };
inline void GatePoints(const tasg::SZone& zone, SGatePoints& out)
{
	const SBox b = BoxFromZone(zone);
	out.foot = Sub(b.center, b.half_axis[1]);
	out.top = Add(b.center, b.half_axis[1]);
	out.lift = Add(out.top, Scale(Up(), kWorldVerticalM));
	const float l = Length(V(b.half_axis[0].x, 0, b.half_axis[0].z)), w = Length(V(b.half_axis[2].x, 0, b.half_axis[2].z));
	out.ring = (l > w ? l : w) + kWorldRingMarginM;
	SVec along = Normalize(V(zone.axis_length.x, 0, zone.axis_length.z));
	if (Length(along) == 0) along = V(1, 0, 0);
	out.turn = Add(out.foot, Scale(along, out.ring));
	out.face[0] = Add(b.center, b.half_axis[0]);
	out.face[1] = Sub(b.center, b.half_axis[0]);
	out.face[2] = out.top;
	out.face[3] = Add(b.center, b.half_axis[2]);
}

// The world dial's radius for a row: kWorldDialM, or past the yaw ring of the row's gate when the two
// would lie within kWorldDialRingGapM of each other.
inline float DialRadiusM(const IEditorModel& m, const SNodeView& v)
{
	int item; tasg::SZone zone;
	if (!world_detail::RowGate(m, v, item, zone)) return kWorldDialM;
	SGatePoints g; GatePoints(zone, g);
	if (fabsf(kWorldDialM - g.ring) >= kWorldDialRingGapM) return kWorldDialM;
	return g.ring + kWorldDialRingGapM;
}

// The screen circle around a circle of radius r on the ground at center: its centre's point and the
// farthest of eight points of the circle from it. FALSE when the centre is not on the screen.
inline bool ScreenCircle(const world_detail::SCam& cam, const SVec& center, float r, float out[3])
{
	if (!cam.Screen(center, out[0], out[1])) return false;
	out[2] = 0;
	for (int k = 0; k < 8; ++k)
	{
		const float a = k * world_detail::kPi / 4;
		float x, y;
		if (!cam.Screen(V(center.x + cosf(a) * r, center.y, center.z + sinf(a) * r), x, y)) continue;
		const float d = sqrtf((x - out[0]) * (x - out[0]) + (y - out[1]) * (y - out[1]));
		if (d > out[2]) out[2] = d;
	}
	return true;
}

inline bool Near(const float p[2], float x, float y, float r) { return (p[0] - x) * (p[0] - x) + (p[1] - y) * (p[1] - y) <= r * r; }

inline ESnapMode Snapping(const SViewState& view) { return view.snap_on ? view.snap : eSnapOff; }

inline float AngleOnGround(const SVec& center, const SVec& p) { return atan2f(p.z - center.z, p.x - center.x) * 180.f / world_detail::kPi; }   // as a zone's yaw: 0 along +x, 90 along +z

// The parameter along the line p + s * u of the point nearest to the ray o + t * d.
inline float LineParam(const SVec& p, const SVec& u, const SVec& o, const SVec& d)
{
	const SVec w0 = Sub(p, o);
	const float a = Dot(u, u), b = Dot(u, d), c = Dot(d, d), dd = Dot(u, w0), e = Dot(d, w0);
	const float denom = a * c - b * b;
	if (fabsf(denom) < 1e-9f) return 0;
	return (b * e - c * dd) / denom;
}

inline bool HitPlane(const SVec& o, const SVec& d, float y, SVec& out)
{
	float t;
	if (!RayPlane(o, d, V(0, y, 0), Up(), t)) return false;
	out = Add(o, Scale(d, t));
	return true;
}

inline void ApplyZone(SFrameContext& f, int item, tasg::SZone zone)
{
	const SDocument& doc = f.model->Document();
	// The item comes from the world layer's caches (the row facts); a model that changed its document
	// without a new revision gets stale drawing, never an edit of another item or a read past the end.
	if (item >= (int)doc.items.size() || (item >= 0 && !(doc.items[item].kind == eItemWait && doc.items[item].info.opcode == tasg::opWaitZone && doc.items[item].info.has_zone))) return;
	const tasg::SZone& now = item < 0 ? doc.header.start_zone : doc.items[item].info.zone;
	// Only the values the drag changed are snapped to the decimals the handles write (three for the
	// centre, the extents and the yaw); a value it did not move keeps its own (a hand-written
	// 318.0125 stays when the gate is only lifted).
	float* const got[6] = { &zone.center.x, &zone.center.y, &zone.center.z, &zone.extents.x, &zone.extents.y, &zone.extents.z };
	const float had[6] = { now.center.x, now.center.y, now.center.z, now.extents.x, now.extents.y, now.extents.z };
	for (int k = 0; k < 6; ++k) if (*got[k] != had[k]) *got[k] = world_detail::Round3(*got[k]);
	if (zone.yaw_deg != now.yaw_deg)
	{
		zone.yaw_deg = world_detail::Round3(WrapDegrees(zone.yaw_deg));
		if (zone.yaw_deg == 0) zone.yaw_deg = 0;                   // no -0 in the text
	}
	tasg::FinalizeZone(zone);
	if (now.center.x == zone.center.x && now.center.y == zone.center.y && now.center.z == zone.center.z && now.extents.x == zone.extents.x &&
	    now.extents.y == zone.extents.y && now.extents.z == zone.extents.z && now.yaw_deg == zone.yaw_deg) return;
	world_detail::OpenGroup(f);
	SEdit e = MakeEdit(eEditSetZone, item, 0, 0, 0.f, std::string(), f.model->AmbientStrafebot());
	e.zone = zone;
	world_detail::ApplyOne(f, e);
}

// Sets the yaw of a row: the yaw() item a drag sets (DragYawItem), or a new one on its node (a jump's
// take-off node), which DragYawItem finds in the frames after.
inline void ApplyYaw(SFrameContext& f, int row_node, float value)
{
	value = world_detail::Round3(WrapDegrees(value));
	if (value == 0) value = 0;
	const int row = world_detail::RowOfNode(*f.nodes, row_node);
	if (row < 0) return;
	const SNodeView& v = (*f.nodes)[row];
	float now = 0;
	const int item = world_detail::DragYawItem(*f.model, v, &now);
	if (item >= 0 && now == value) return;
	world_detail::OpenGroup(f);
	if (item >= 0) world_detail::ApplyOne(f, MakeEdit(eEditSetValue, item, 0, 0, value, std::string(), f.model->AmbientStrafebot()));
	else world_detail::ApplyOne(f, MakeEdit(eEditAddItem, v.is_jump ? v.takeoff_node : v.node, -1, 0, 0.f, "yaw(" + tasg::FormatFloatShortest(value) + ")", f.model->AmbientStrafebot()));
	BuildNodeViews(*f.model, *f.nodes);
}

inline void Handle(ui::CDrawList& d, const SWorldFrame& frame, float scale, const float p[2], bool round, ui::Color fill)
{
	(void)frame;
	const float size = Snap(kWorldHandlePx * scale), line = kWorldHandleLine * scale;
	if (round) { d.Circle(p[0], p[1], size * 0.5f + line, ui::kOnAccent); d.Circle(p[0], p[1], size * 0.5f, fill); return; }
	const ui::SRect r = ui::MakeRect(Snap(p[0] - size * 0.5f), Snap(p[1] - size * 0.5f), size, size);
	d.Rect(ui::Inset(r, -line), ui::kOnAccent);
	d.Rect(r, fill);
}

// The yaw value of a row when a drag begins: the yaw() item the drag sets (DragYawItem), else the look of its sample.
inline float RowYaw(const SFrameContext& f, const SNodeView& v)
{
	float yaw = 0;
	if (world_detail::DragYawItem(*f.model, v, &yaw) >= 0) return yaw;
	if (v.reached && v.tick >= 0 && (size_t)v.tick < f.model->SampleCount()) return WrapDegrees(f.model->Sample((size_t)v.tick).yaw * 180.f / world_detail::kPi);
	return 0;
}

// The move handle's path snap reads the path as it was at the press (G2-I1): the trail projected
// this frame (the frame of the press, whose camera the drag projects with) and the samples of its
// stretch, with the reach of the tangent's rule on either side.
inline void NoteTrail(const IEditorModel& m)
{
	SWorldState& s = WorldState();
	s.drag_trail = s.trail_points[0];
	s.drag_samples.clear(); s.drag_samples_from = 0;
	const size_t count = m.SampleCount();
	if (s.drag_trail.empty() || !count) { s.drag_trail.clear(); return; }
	const size_t kMargin = 50;               // PathTangentYaw's reach
	const size_t first = s.drag_trail.front().tick, last = s.drag_trail.back().tick;
	const size_t from = first > kMargin ? first - kMargin : 0, to = last + kMargin + 1 < count ? last + kMargin + 1 : count;
	if (last >= count || from >= to) { s.drag_trail.clear(); return; }
	s.drag_samples_from = from;
	s.drag_samples.resize(to - from);
	for (size_t t = from; t < to; ++t)
	{
		const SSample& smp = m.Sample(t);
		SWorldNotedSample& n = s.drag_samples[t - from];
		for (int k = 0; k < 3; ++k) { n.pos[k] = smp.pos[k]; n.vel[k] = smp.vel[k]; }
		n.yaw = smp.yaw;
	}
}

inline void BeginBubble(SFrameContext& f, int row)
{
	SWorldState& s = WorldState();
	world_detail::NextJump(*f.model, *f.nodes, row, s.bubble_jump, s.bubble_jump_m, s.bubble_landing);
	s.bubble_last = (int)f.model->SampleCount() - 1;
}

// The screen points of the selected gate's handles (four faces, lift, turn, base; up to seven), the
// base where the gate stands (DrawGizmos may move its handle out of a disc).
inline int GateHandlePoints(const world_detail::SCam& cam, const IEditorModel& m, const SNodeView& v, float out[14])
{
	int item; tasg::SZone zone;
	if (!world_detail::RowGate(m, v, item, zone)) return 0;
	SGatePoints g; GatePoints(zone, g);
	const SVec p[7] = { g.face[0], g.face[1], g.face[2], g.face[3], g.lift, g.turn, g.foot };
	int n = 0;
	for (int k = 0; k < 7; ++k) if (cam.Screen(p[k], out[n * 2], out[n * 2 + 1])) ++n;
	return n;
}

// The points the dial's tag keeps clear of: the gate's handle points and the move handle where
// DrawGizmos last placed it (out of a disc), so that the three callers place the tag alike.
inline int TagAvoidPoints(const world_detail::SCam& cam, const IEditorModel& m, const SNodeView& v, float out[16])
{
	int n = GateHandlePoints(cam, m, v, out);
	const SWorldState& s = WorldState();
	if (n > 0 && s.gizmo_base_node == v.node) { out[n * 2] = s.gizmo_base[0]; out[n * 2 + 1] = s.gizmo_base[1]; ++n; }
	return n;
}

// The dial's value tag of text_w by line_h: up and to the right of the knob as the mockup has it,
// else the first of up-left, down-right and down-left that keeps kWorldHandleClearPx from every
// handle point (n of them); up-right when none does.
inline ui::SRect DialTag(const world_detail::SCam& cam, float text_w, float line_h, float kx, float ky, const float* pts, int n)
{
	using namespace ui;
	const float gap = Snap(cam.Px(kWorldDialKnobR + kWorldLabelGap)), w = Snap(text_w + 2 * cam.Px(kWorldBadgePadX));
	const float clear = cam.Px(kWorldHandlePx * 0.5f + kWorldHandleLine + kWorldHandleClearPx);
	SRect first = MakeRect(0, 0, 0, 0);
	for (int c = 0; c < 4; ++c)
	{
		const bool right = c == 0 || c == 2, up = c < 2;
		const float x0 = right ? Snap(kx + gap) : Snap(kx - gap - w);
		const float y0 = (up ? Snap(ky - gap - line_h * 0.5f) : Snap(ky + gap - line_h * 0.5f)) - 1;
		const SRect r = MakeRect(x0, y0, w, line_h + 2);
		if (c == 0) first = r;
		bool free = true;
		for (int k = 0; k < n && free; ++k)
			if (pts[k * 2] > r.x0 - clear && pts[k * 2] < r.x1 + clear && pts[k * 2 + 1] > r.y0 - clear && pts[k * 2 + 1] < r.y1 + clear) free = false;
		if (free) return r;
	}
	return first;
}

}   // namespace gizmo_detail

void DrawGizmos(SFrameContext& f, const SWorldFrame& frame, CWorldDrawList& out_3d)
{
	using namespace world_detail;
	using namespace gizmo_detail;
	using namespace ui;
	SWorldState& s = WorldState();
	s.handles.gate = false; s.handles.dial = false; s.handles.gate_item = -1; s.handles.dial_item = -1;
	const int base_was = s.gizmo_base_node; const float base_was_at[2] = { s.gizmo_base[0], s.gizmo_base[1] };
	s.gizmo_base_node = -1;
	const int row = SelectedRow(f);
	if (row < 0) return;
	const SCam cam(frame, f.c->Scale());
	const SNodeView& v = (*f.nodes)[row];
	CDrawList& d = f.c->Draw();
	int item; tasg::SZone zone;
	if (RowGate(*f.model, v, item, zone))
	{
		SGatePoints g; GatePoints(zone, g);
		const Color c = item < 0 ? kStart : kAccent;
		GroundArc(out_3d, cam, g.foot, g.ring, 0, 360, cam.Px(kWorldRingPx), WithAlpha(c, kWorldGateRingAlpha), kWorldGateSeeThrough);
		Band2(out_3d, cam, g.top, g.lift, cam.Px(kWorldRingPx), c, kWorldGateSeeThrough);
		bool ok = cam.Screen(g.foot, s.handles.move[0], s.handles.move[1]) && cam.Screen(g.lift, s.handles.lift[0], s.handles.lift[1]) &&
		          cam.Screen(g.turn, s.handles.turn[0], s.handles.turn[1]);
		for (int k = 0; k < 4 && ok; ++k) ok = cam.Screen(g.face[k], s.handles.face[k][0], s.handles.face[k][1]);
		if (ok)
		{
			// The move handle stands at the gate's base centre; where a disc covers that point it
			// moves out of the disc, away from its centre, with a leader line back to the base.
			const float foot_x = s.handles.move[0], foot_y = s.handles.move[1];
			const float clear = cam.Px(kWorldDiscR + kWorldHandlePx * 0.5f + kWorldHandleClearPx);
			for (int pass = 0; pass < 4; ++pass)
			{
				bool moved = false;
				for (size_t k = 0; k < s.disc_nodes.size(); ++k)
				{
					const float cx = s.disc_xy[k * 2], cy = s.disc_xy[k * 2 + 1];
					float dx = s.handles.move[0] - cx, dy = s.handles.move[1] - cy;
					const float dist = sqrtf(dx * dx + dy * dy);
					if (dist >= clear) continue;
					if (dist < 0.5f) { dx = 0; dy = 1; } else { dx /= dist; dy /= dist; }      // straight down when on the centre
					s.handles.move[0] = cx + dx * clear; s.handles.move[1] = cy + dy * clear;
					moved = true;
				}
				if (!moved) break;
			}
			if (s.handles.move[0] != foot_x || s.handles.move[1] != foot_y)
			{
				d.Line(foot_x, foot_y, s.handles.move[0], s.handles.move[1], cam.Px(kWorldDiscLeaderPx), kWorldDiscLeader);
				d.Circle(foot_x, foot_y, cam.Px(kWorldDiscAnchorR), kWorldDiscLeader);
			}
			s.handles.gate = true; s.handles.gate_item = item;
			// The discs' layout (made before the gizmo is drawn) keeps the selected row's badges off this
			// handle: when it stands elsewhere than last frame, the layout is made again.
			if (base_was != v.node || base_was_at[0] != s.handles.move[0] || base_was_at[1] != s.handles.move[1]) s.layout_valid = false;
			s.gizmo_base_node = v.node; s.gizmo_base[0] = s.handles.move[0]; s.gizmo_base[1] = s.handles.move[1];
			for (int k = 0; k < 4; ++k) Handle(d, frame, cam.scale, s.handles.face[k], false, kText);
			Handle(d, frame, cam.scale, s.handles.lift, true, c);
			Handle(d, frame, cam.scale, s.handles.turn, true, c);
			Handle(d, frame, cam.scale, s.handles.move, true, kText);
		}
	}
	float yaw = 0;
	const int yaw_item = YawItem(*f.model, v, &yaw);
	SVec center;
	if (yaw_item >= 0 && RowPlace(*f.model, v, center))          // while the dial is dragged, the centre of its press
	{
		float dx, dz; DirectionFromYaw(yaw, dx, dz);
		const float dial_r = DialRadiusM(*f.model, v);
		const SVec knob = V(center.x + dx * dial_r, center.y, center.z + dz * dial_r);
		GroundArc(out_3d, cam, center, dial_r, 0, 360, cam.Px(kWorldDialRingPx), WithAlpha(kCatLook, kWorldDialRingAlpha), kWorldSeeThrough);
		GroundArc(out_3d, cam, center, dial_r, yaw - kWorldDialArcDeg, yaw + kWorldDialArcDeg, cam.Px(kWorldDialPx), kCatLook, kWorldSeeThrough);
		Band2(out_3d, cam, center, knob, cam.Px(kWorldIntentPx), kCatLook, kWorldSeeThrough);
		if (cam.Screen(center, s.handles.dial_center[0], s.handles.dial_center[1]) && cam.Screen(knob, s.handles.dial_knob[0], s.handles.dial_knob[1]))
		{
			s.handles.dial = true; s.handles.dial_item = yaw_item;
			const float kx = s.handles.dial_knob[0], ky = s.handles.dial_knob[1];
			d.Circle(kx, ky, cam.Px(kWorldDialKnobR) + cam.Px(kWorldDialKnobLine), kOnAccent);
			d.Circle(kx, ky, cam.Px(kWorldDialKnobR), kCatLook);
			char text[32];
			snprintf(text, sizeof(text), "yaw %.3f", yaw);
			// The value on a dark tag up and to the right of the knob, as the mockup has it, or at another
			// corner of the knob when that one would touch a handle of the gate (DialTag).
			float pts[16];
			const int n = TagAvoidPoints(cam, *f.model, v, pts);
			const SRect tag = DialTag(cam, d.TextWidth(eFontSmall, text), d.LineHeight(eFontSmall), kx, ky, pts, n);
			s.handles.dial_tag[0] = tag.x0; s.handles.dial_tag[1] = tag.y0; s.handles.dial_tag[2] = tag.x1; s.handles.dial_tag[3] = tag.y1;
			d.RoundRect(tag, Snap(Height(tag) * 0.5f), WithAlpha(kOnAccent, kWorldPillAlpha));
			d.TextIn(eFontSmall, tag, 0, 0, kWorldChangerText, text);
		}
	}
}

int GizmoKeepOut(SFrameContext& f, const SWorldFrame& frame, float out[12])
{
	using namespace world_detail;
	using namespace gizmo_detail;
	const int row = SelectedRow(f);
	if (row < 0 || !f.model) return 0;
	const SCam cam(frame, f.c->Scale());
	const SNodeView& v = (*f.nodes)[row];
	int n = 0;
	int item; tasg::SZone zone;
	if (RowGate(*f.model, v, item, zone))
	{
		SGatePoints g; GatePoints(zone, g);
		if (ScreenCircle(cam, g.foot, g.ring, out + n * 3)) { out[n * 3 + 2] += cam.Px(kWorldHandlePx); ++n; }
		// The gate's top with its lift handle.
		float tx, ty, lx, ly;
		if (cam.Screen(g.top, tx, ty) && cam.Screen(g.lift, lx, ly))
		{
			out[n * 3] = (tx + lx) * 0.5f; out[n * 3 + 1] = (ty + ly) * 0.5f;
			out[n * 3 + 2] = sqrtf((tx - lx) * (tx - lx) + (ty - ly) * (ty - ly)) * 0.5f + cam.Px(kWorldHandlePx);
			++n;
		}
	}
	float yaw = 0;
	SVec center;
	if (YawItem(*f.model, v, &yaw) >= 0 && RowPlace(*f.model, v, center))
	{
		const float dial_r = DialRadiusM(*f.model, v);
		if (ScreenCircle(cam, center, dial_r, out + n * 3)) { out[n * 3 + 2] += cam.Px(kWorldDialKnobR); ++n; }
		// The value tag right of the knob (as DrawGizmos places it).
		float dx, dz, kx, ky; DirectionFromYaw(yaw, dx, dz);
		if (cam.Screen(V(center.x + dx * dial_r, center.y, center.z + dz * dial_r), kx, ky))
		{
			CDrawList& d = f.c->Draw();
			char text[32]; snprintf(text, sizeof(text), "yaw %.3f", yaw);
			float pts[16];
			const int np = TagAvoidPoints(cam, *f.model, v, pts);
			const SRect tag = DialTag(cam, d.TextWidth(eFontSmall, text), d.LineHeight(eFontSmall), kx, ky, pts, np);
			out[n * 3] = (tag.x0 + tag.x1) * 0.5f; out[n * 3 + 1] = (tag.y0 + tag.y1) * 0.5f; out[n * 3 + 2] = Width(tag) * 0.5f;
			++n;
		}
	}
	return n;
}

int GizmoObstacles(SFrameContext& f, const SWorldFrame& frame, float out[27], ui::SRect& out_tag)
{
	using namespace world_detail;
	using namespace gizmo_detail;
	using namespace ui;
	out_tag = MakeRect(0, 0, 0, 0);
	const int row = SelectedRow(f);
	if (row < 0 || !f.model) return 0;
	const SCam cam(frame, f.c->Scale());
	const SNodeView& v = (*f.nodes)[row];
	float pts[14];
	const int np = GateHandlePoints(cam, *f.model, v, pts);
	const float handle = cam.Px(kWorldHandlePx * 0.5f + kWorldHandleLine);
	int n = 0;
	for (int k = 0; k < np; ++k) { out[n * 3] = pts[k * 2]; out[n * 3 + 1] = pts[k * 2 + 1]; out[n * 3 + 2] = handle; ++n; }
	float avoid[16];
	const int na = TagAvoidPoints(cam, *f.model, v, avoid);
	// The move handle also where DrawGizmos last placed it (moved out of a disc).
	for (int k = np; k < na; ++k) { out[n * 3] = avoid[k * 2]; out[n * 3 + 1] = avoid[k * 2 + 1]; out[n * 3 + 2] = handle; ++n; }
	float yaw = 0;
	SVec center;
	if (YawItem(*f.model, v, &yaw) >= 0 && RowPlace(*f.model, v, center))
	{
		const float dial_r = DialRadiusM(*f.model, v);
		float dx, dz, kx, ky; DirectionFromYaw(yaw, dx, dz);
		if (cam.Screen(V(center.x + dx * dial_r, center.y, center.z + dz * dial_r), kx, ky))
		{
			out[n * 3] = kx; out[n * 3 + 1] = ky; out[n * 3 + 2] = cam.Px(kWorldDialKnobR + kWorldDialKnobLine); ++n;
			CDrawList& d = f.c->Draw();
			char text[32]; snprintf(text, sizeof(text), "yaw %.3f", yaw);
			out_tag = DialTag(cam, d.TextWidth(eFontSmall, text), d.LineHeight(eFontSmall), kx, ky, avoid, na);
		}
	}
	return n;
}

bool GizmoPress(SFrameContext& f, const SWorldFrame& frame, float x, float y)
{
	using namespace world_detail;
	using namespace gizmo_detail;
	using namespace ui;
	SWorldState& s = WorldState();
	const SInput& in = f.c->Input();
	const int row = SelectedRow(f);
	if (row < 0 || f.model->Document().read_only) return false;      // a read-only script: a press is a click
	const SCam cam(frame, f.c->Scale());
	const SNodeView& v = (*f.nodes)[row];
	const float r = cam.Px(kWorldHandleHitPx);
	s.drag_row = v.node;
	// The row's place, noted for the whole drag (G2-I1): the dial turns about it and is drawn there.
	s.drag_center_known = v.reached && v.tick >= 0 && (size_t)v.tick < f.model->SampleCount();
	s.drag_center = s.drag_center_known ? PosOf(f.model->Sample((size_t)v.tick)) : V(0, 0, 0);
	s.drag_trail.clear(); s.drag_samples.clear();
	if (in.alt)
	{
		s.drag = eWorldDragAlt; s.value_start = RowYaw(f, v);
		BeginBubble(f, row);
		return true;
	}
	const SWorldHandles& h = s.handles;
	SVec o, d; cam.Ray(x, y, o, d);
	// A dial needs the row's place: the handles recorded in a frame long ago (a boot) are not trusted
	// for a row the path does not reach now.
	if (h.dial && s.drag_center_known && Near(h.dial_knob, x, y, r))
	{
		s.drag = eWorldDragDial; s.drag_item = h.dial_item; s.value_start = RowYaw(f, v);
		const SVec center = s.drag_center;
		SVec hit;
		s.angle_start = HitPlane(o, d, center.y, hit) ? YawFromDirection(hit.x - center.x, hit.z - center.z) : s.value_start;
		BeginBubble(f, row);
		return true;
	}
	int item; tasg::SZone zone;
	if (!h.gate || !RowGate(*f.model, v, item, zone)) return false;
	s.drag_item = item; s.zone_start = zone;
	SGatePoints g; GatePoints(zone, g);
	// The nearest handle within reach; the move handle wins a tie.
	const float* points[7] = { h.move, h.lift, h.turn, h.face[0], h.face[1], h.face[2], h.face[3] };
	int best = -1; float best_d2 = r * r;
	for (int k = 0; k < 7; ++k)
	{
		const float d2 = (points[k][0] - x) * (points[k][0] - x) + (points[k][1] - y) * (points[k][1] - y);
		if (d2 < best_d2 || (k == 0 && d2 <= best_d2)) { best_d2 = d2; best = k; }
	}
	SVec hit;
	switch (best)
	{
	case 0:
		s.drag = eWorldDragMove;
		s.grab_offset = HitPlane(o, d, g.foot.y, hit) ? Sub(g.foot, hit) : V(0, 0, 0);
		NoteTrail(*f.model);
		return true;
	case 1:
		s.drag = eWorldDragLift; s.param_start = LineParam(g.top, Up(), o, d);
		return true;
	case 2:
		s.drag = eWorldDragTurn; s.value_start = zone.yaw_deg;
		s.angle_start = HitPlane(o, d, g.foot.y, hit) ? AngleOnGround(g.foot, hit) : 0;
		return true;
	case -1:
		return false;
	default: {
		s.drag = eWorldDragFace; s.drag_face = best - 3;
		// The offset of the press from the face (G2-M5): the face follows the pointer's move, not its place.
		if (s.drag_face == 2) s.param_start = LineParam(g.foot, Up(), o, d) - zone.extents.y * 2;
		else
		{
			const SBox b = BoxFromZone(zone);
			SVec u = Normalize(b.half_axis[s.drag_face == 3 ? 2 : 0]);
			if (s.drag_face == 1) u = Scale(u, -1);
			s.param_start = Length(u) > 0 ? LineParam(b.center, u, o, d) - (s.drag_face == 3 ? zone.extents.z : zone.extents.x) : 0;
		}
		return true;
	}
	}
}

void GizmoDrag(SFrameContext& f, const SWorldFrame& frame, IWorldQuery& query)
{
	using namespace world_detail;
	using namespace gizmo_detail;
	using namespace ui;
	SWorldState& s = WorldState();
	const SInput& in = f.c->Input();
	const SCam cam(frame, f.c->Scale());
	const SViewState& view = *f.view;
	const ESnapMode snap = Snapping(view);
	const float fine = in.ctrl ? kDragFine : 1.f;
	SVec o, d; cam.Ray(in.mouse_x, in.mouse_y, o, d);
	if (s.drag == eWorldDragAlt || s.drag == eWorldDragDial)
	{
		float value;
		if (s.drag == eWorldDragAlt) value = s.value_start + (in.mouse_x - s.press_x) * kDialAltDegPerPx * fine;
		else
		{
			// About the place noted at the press, not the row's sample of this frame (G2-I1).
			if (!s.drag_center_known) return;
			const SVec center = s.drag_center;
			SVec hit;
			if (!HitPlane(o, d, center.y, hit)) return;
			const float angle = YawFromDirection(hit.x - center.x, hit.z - center.z);
			value = in.ctrl ? s.value_start + WrapDegrees(angle - s.angle_start) * kDragFine : angle;
		}
		if (in.shift || snap == eSnapGrid) value = SnapValue(value, view.angle_step);
		ApplyYaw(f, s.drag_row, value);
		return;
	}
	tasg::SZone z = s.zone_start;
	SGatePoints g; GatePoints(z, g);
	const float half_h = z.extents.y;
	switch (s.drag)
	{
	case eWorldDragMove: {
		SVec foot = g.foot;
		bool placed = false;
		if (snap == eSnapPath && !s.drag_samples.empty())
		{
			// The path as it was at the press (NoteTrail): the path behind the gate follows the gate's
			// place, and in the frame after each change the session has cut it at the changed tick.
			const SNotedPositions pos = { &s };
			const int t = PickTickIn(s.drag_trail, pos, cam, in.mouse_x, in.mouse_y, cam.Px(kWorldSnapPathPx));
			if (t >= 0)
			{
				foot = pos((size_t)t);
				const SNotedSamples noted = { &s };
				z.yaw_deg = world_detail::RoundDerivedAngle(-geometry_detail::TangentYaw(noted, s.drag_samples_from, s.drag_samples_from + s.drag_samples.size(), (size_t)t));
				placed = true;
			}
		}
		else if (snap == eSnapGround)
		{
			const float origin[3] = { o.x, o.y, o.z }, direction[3] = { d.x, d.y, d.z };
			float distance, normal[3];
			if (query.RayLevel(origin, direction, kWorldRayProbeM, distance, normal)) { foot = Add(o, Scale(d, distance)); placed = true; }
		}
		if (!placed)
		{
			// The plane met farther than a ray into the level looks (the pointer just below the horizon)
			// moves nothing (G2-M3).
			SVec hit;
			if (!HitPlane(o, d, g.foot.y, hit) || Length(Sub(hit, o)) > kWorldRayProbeM) return;
			foot = Add(hit, s.grab_offset);
			if (fine != 1.f) foot = Add(g.foot, Scale(Sub(foot, g.foot), fine));      // Left Ctrl: finer
			if (snap == eSnapGrid) { foot.x = SnapValue(foot.x, view.grid_step); foot.z = SnapValue(foot.z, view.grid_step); }
		}
		z.center.x = foot.x; z.center.y = foot.y + half_h; z.center.z = foot.z;
		break;
	}
	case eWorldDragLift: {
		float dy = (LineParam(g.top, Up(), o, d) - s.param_start) * fine;
		float y = s.zone_start.center.y + dy;
		if (snap == eSnapGrid) y = SnapValue(y, view.grid_step);
		z.center.y = y;
		break;
	}
	case eWorldDragTurn: {
		SVec hit;
		if (!HitPlane(o, d, g.foot.y, hit)) return;
		float yaw = s.value_start + WrapDegrees(AngleOnGround(g.foot, hit) - s.angle_start) * fine;
		if (snap == eSnapGrid || in.shift) yaw = SnapValue(yaw, view.angle_step);
		z.yaw_deg = yaw;
		break;
	}
	case eWorldDragFace: {
		const SBox b = BoxFromZone(s.zone_start);
		if (s.drag_face == 2)
		{
			// Height: the foot stays where it is.
			float h = LineParam(g.foot, Up(), o, d) - s.param_start;
			h = s.zone_start.extents.y * 2 + (h - s.zone_start.extents.y * 2) * fine;
			if (snap == eSnapGrid) h = SnapValue(h, view.grid_step);
			float half = h * 0.5f;
			if (half < kWorldGateMinHalf) half = kWorldGateMinHalf;
			z.extents.y = half; z.center.y = g.foot.y + half;
		}
		else
		{
			const int axis = s.drag_face == 3 ? 2 : 0;
			SVec u = Normalize(b.half_axis[axis]);
			if (Length(u) == 0) return;
			if (s.drag_face == 1) u = Scale(u, -1);
			const float start_half = axis == 0 ? s.zone_start.extents.x : s.zone_start.extents.z;
			float half = start_half + (LineParam(b.center, u, o, d) - s.param_start - start_half) * fine;
			if (snap == eSnapGrid) half = SnapValue(half, view.grid_step * 0.5f);
			if (half < kWorldGateMinHalf) half = kWorldGateMinHalf;
			if (axis == 0) z.extents.x = half; else z.extents.z = half;
		}
		break;
	}
	default:
		return;
	}
	ApplyZone(f, s.drag_item, z);
}

}
