// Definitions of TasEdWorldLayer.h except the gizmos (TasEdGizmo.inl). Compiled once per program,
// after core/TasEdGeometry.inl, core/TasEdElements.inl, TasEdInspector.inl and TasEdWorldDraw.inl,
// before TasEdGizmo.inl, which uses the helpers of world_detail.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <float.h>
#include <climits>
#include <algorithm>
#include "TasEdWorldLayer.h"
#include "../core/TasEdStats.h"

namespace tased {

namespace world_detail {

using namespace ui;

const float kPi = 3.14159265f;
const char* const kDotUtf8 = " \xC2\xB7 ";       // " · "

inline SWorldState& Storage() { static SWorldState s; return s; }
inline bool& Ready() { static bool ready = false; return ready; }

inline SVec V(float x, float y, float z) { SVec v = { x, y, z }; return v; }
inline SVec PosOf(const SSample& s) { return V(s.pos[0], s.pos[1], s.pos[2]); }
inline SVec Up() { return V(0, 1, 0); }
// Luma of a colour, 0 to 1: 0.2126 R + 0.7152 G + 0.0722 B of the 0 to 1 channel values.
inline float FlowLuma(Color c) { return (0.2126f * ((c >> 16) & 0xFF) + 0.7152f * ((c >> 8) & 0xFF) + 0.0722f * (c & 0xFF)) / 255.f; }
inline SVec Min(const SVec& a, const SVec& b) { return V(a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y, a.z < b.z ? a.z : b.z); }
inline SVec Max(const SVec& a, const SVec& b) { return V(a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y, a.z > b.z ? a.z : b.z); }
inline float Horizontal(const float v[3]) { return sqrtf(v[0] * v[0] + v[2] * v[2]); }
inline float RoundDerivedAngle(float v) { return SnapToStep(v, kDerivedAngleDecimals); }   // the decimals a derived yaw is written with (SnapToStep)
inline float Round3(float v) { return SnapToStep(v, kEditDecimals); }

// The camera of the frame: projection to the screen and the size of a pixel at a point.
struct SCam {
	const SWorldFrame* fr; SMat4 vp; SVec forward; float scale;
	SCam(const SWorldFrame& frame, float s) : fr(&frame), scale(s)
	{
		vp = Mul(frame.view, frame.proj);
		forward = V(frame.view.m[2], frame.view.m[6], frame.view.m[10]);
	}
	bool Screen(const SVec& p, float& x, float& y) const { float d; return Project(vp, p, fr->screen_w, fr->screen_h, x, y, d) && d >= 0; }
	float MetresPerPixel(const SVec& p) const
	{
		float distance = Dot(Sub(p, fr->eye), forward);
		if (distance < 0.05f) distance = 0.05f;
		return distance * 2 / (fr->proj.m[5] * fr->screen_h);
	}
	void Ray(float x, float y, SVec& o, SVec& d) const { ScreenRay(fr->view, fr->proj, fr->screen_w, fr->screen_h, x, y, o, d); }
	float Px(float reference) const { return reference * scale; }
};

// The unit vector across a band from a to b that faces the camera.
inline SVec Across(const SCam& cam, const SVec& a, const SVec& b) { return Normalize(Cross(Sub(b, a), Sub(a, cam.fr->eye))); }

// A camera-facing band from a to b, px device pixels wide at both ends, colour per end.
inline void Band(CWorldDrawList& out, bool see_through, const SCam& cam, const SVec& a, const SVec& b, float px, ui::Color ca, ui::Color cb)
{
	const SVec side = Across(cam, a, b);
	if (Length(side) == 0) return;
	const SVec sa = Scale(side, px * 0.5f * cam.MetresPerPixel(a)), sb = Scale(side, px * 0.5f * cam.MetresPerPixel(b));
	out.QuadColors(see_through, Sub(a, sa), Sub(b, sb), Add(b, sb), Add(a, sa), ca, cb, cb, ca);
}

// Depth-tested at full strength and see-through at a part of it.
inline void Band2(CWorldDrawList& out, const SCam& cam, const SVec& a, const SVec& b, float px, ui::Color c, float see_alpha)
{
	Band(out, false, cam, a, b, px, c, c);
	Band(out, true, cam, a, b, px, ui::WithAlpha(c, see_alpha), ui::WithAlpha(c, see_alpha));
}

// A circle in the ground plane (or an arc of it: angles in degrees as the script's yaw).
inline void GroundArc(CWorldDrawList& out, const SCam& cam, const SVec& center, float radius, float from_deg, float to_deg, float px, ui::Color c, float see_alpha)
{
	const int segments = kWorldCircleSegments;
	SVec last = center;
	for (int i = 0; i <= segments; ++i)
	{
		float dx, dz;
		DirectionFromYaw(from_deg + (to_deg - from_deg) * i / segments, dx, dz);
		const SVec p = V(center.x + dx * radius, center.y, center.z + dz * radius);
		if (i > 0) Band2(out, cam, last, p, px, c, see_alpha);
		last = p;
	}
}

inline void Corners(const SBox& b, SVec out[8])
{
	for (int i = 0; i < 8; ++i)
		out[i] = Add(Add(Add(b.center, Scale(b.half_axis[0], (i & 1) ? 1.f : -1.f)), Scale(b.half_axis[1], (i & 2) ? 1.f : -1.f)), Scale(b.half_axis[2], (i & 4) ? 1.f : -1.f));
}

// TRUE when p lies inside the box grown by margin metres along each of its axes.
inline bool InsideBoxGrown(const SBox& b, const SVec& p, float margin)
{
	const SVec d = Sub(p, b.center);
	for (int k = 0; k < 3; ++k)
	{
		const float length2 = Dot(b.half_axis[k], b.half_axis[k]);
		if (length2 <= 0) return false;
		const float length = sqrtf(length2);
		if (fabsf(Dot(d, b.half_axis[k])) / length > length + margin) return false;
	}
	return true;
}

// The filled faces of a box; none when the camera stands inside it (or within kWorldVolumeInsideM
// of it, where the near plane already cuts a face), so that a volume never covers the view from
// inside: there only its edges are drawn. A camera beside or just outside a large volume would see a
// face fill a large part of the view: a face is filled only when all its corners are in front of the
// camera and its area on the screen is at most kWorldVolumeFillMaxScreen of the world view; otherwise
// only the outline (BoxEdges) shows it.
inline void BoxFaces(CWorldDrawList& out, const SCam& cam, const SBox& b, ui::Color c)
{
	if (InsideBoxGrown(b, cam.fr->eye, kWorldVolumeInsideM)) return;
	SVec k[8]; Corners(b, k);
	static const int faces[6][4] = { { 0, 2, 6, 4 }, { 1, 3, 7, 5 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 1, 3, 2 }, { 4, 5, 7, 6 } };
	const float view_area = ui::Width(cam.fr->world_rect) * ui::Height(cam.fr->world_rect);
	for (int f = 0; f < 6; ++f)
	{
		float x[4], y[4], depth;
		bool in_front = true;
		for (int i = 0; i < 4 && in_front; ++i) in_front = Project(cam.vp, k[faces[f][i]], cam.fr->screen_w, cam.fr->screen_h, x[i], y[i], depth);
		if (!in_front) continue;
		float area = 0;                                              // shoelace over the four corners
		for (int i = 0; i < 4; ++i) area += x[i] * y[(i + 1) & 3] - x[(i + 1) & 3] * y[i];
		if (fabsf(area) * 0.5f > view_area * kWorldVolumeFillMaxScreen) continue;
		out.Quad(false, k[faces[f][0]], k[faces[f][1]], k[faces[f][2]], k[faces[f][3]], c);
	}
}

inline void BoxEdges(CWorldDrawList& out, const SCam& cam, const SBox& b, float px, ui::Color c, float see_alpha)
{
	SVec k[8]; Corners(b, k);
	for (int i = 0; i < 8; ++i)
		for (int bit = 1; bit < 8; bit <<= 1)
			if (!(i & bit)) Band2(out, cam, k[i], k[i | bit], px, c, see_alpha);
}

inline bool InsideBox(const SBox& b, const SVec& p)
{
	const SVec d = Sub(p, b.center);
	for (int k = 0; k < 3; ++k)
	{
		const float length2 = Dot(b.half_axis[k], b.half_axis[k]);
		if (length2 <= 0 || fabsf(Dot(d, b.half_axis[k])) > length2) return false;
	}
	return true;
}

inline std::string Cp(const std::string& utf8) { std::string out; Utf8ToCp1251(utf8, out); return out; }
// The words at the script's finish when the game outside gives lockstep back after it (spec R13, review
// B-18), code page 1251: the tail after it is drawn, but the verification does not cover it.
static const char* const kWorldTailText = "script ends \xB7 the tail after it is not verified (outside leaves lockstep)";

// The document's nodes and the tick each wait resolved on (node 0: 0 when there is a path; -1 never).
struct SDocTicks {
	std::vector<SNode> nodes; std::vector<int> ticks;
	explicit SDocTicks(const IEditorModel& m)
	{
		BuildNodes(m.Document(), nodes);
		ticks.resize(nodes.size());
		for (size_t k = 0; k < nodes.size(); ++k) ticks[k] = k == 0 ? (m.SampleCount() ? 0 : -1) : m.TokenTick(nodes[k].wait_item);
	}
	int NodeAt(int tick) const                  // the last node whose wait resolved at or before the tick
	{
		int best = 0;
		for (size_t k = 1; k < nodes.size(); ++k) if (ticks[k] >= 0 && ticks[k] <= tick) best = (int)k;
		return best;
	}
};

// The node that follows a new element inserted after the node `after` is a timer wait (waitPH or waitMS)
// that resolves after the tick r: it can give up the ticks the new wait costs and keep its tick
// (eEditInsertNode with c = 2 for a waitPH, c = 3 for a waitMS). A wait costs a tick at the least, so r
// must be before its tick. The wait's opcode, 0 when there is no such wait.
inline int TimerAfter(const SDocument& doc, const SDocTicks& dt, int after, int r)
{
	const int next = ElementInsertedAfter(doc, after) + 1;
	if (next < 0 || next >= (int)dt.nodes.size()) return 0;
	const int w = dt.nodes[next].wait_item;
	if (w < 0 || dt.ticks[next] <= r) return 0;
	const int op = doc.items[w].info.opcode;
	return op == tasg::opWaitPH || op == tasg::opWaitMS ? op : 0;
}

// The milliseconds one tick advances a waitMS (the timer text's unit: the pip of the shell uses it too).
// A tick of a step that is not a whole number of ms advances logical time by the rounded step
// (TASLockstepTickMs), so a waitMS of a 60 Hz run costs more or fewer ticks than the count says; whole
// ms ticks (fixed_step 0.01, the default) are exact.
inline float TickMs(const IEditorModel& m)
{
	SInfoView info; m.Info(info);
	const float ms = floorf(info.tick_seconds * 1000.f + 0.5f);
	return ms >= 1.f ? ms : 1.f;
}

// The physics steps of one tick (Info's lockstep; a session takes 1 to 4, and 0, no lockstep, counts as
// 1): waitPH(n) waits n steps, which the replayer counts from the tick the wait began, ceil(n / steps)
// ticks (E-I5 of the whole-branch review, Task 20 of plan 2). The counts the world layer writes into a
// waitPH are ticks times this, as a waitMS's are ticks times TickMs.
inline int TickSteps(const IEditorModel& m)
{
	SInfoView info; m.Info(info);
	return info.lockstep > 1 ? info.lockstep : 1;
}

// Sets c and value of an insert edit so that the wait `op` that follows gives up `ticks` ticks (in its
// own unit: steps for a waitPH, milliseconds for a waitMS).
inline void GiveUpTicks(SEdit& e, int op, int ticks, float tick_ms, int tick_steps)
{
	e.c = op == tasg::opWaitMS ? 3 : 2;
	e.value = op == tasg::opWaitMS ? (float)ticks * tick_ms : (float)(ticks * tick_steps);
}

inline int RowOfNode(const std::vector<SNodeView>& rows, int node)
{
	for (size_t i = 0; i < rows.size(); ++i) if (rows[i].node == node) return (int)i;
	return -1;
}

inline int SelectedRow(const SFrameContext& f)
{
	if (!f.view || f.view->selected_nodes.empty() || !f.nodes) return -1;
	return RowOfNode(*f.nodes, f.view->selected_nodes[0]);
}

inline bool IsSelected(const SFrameContext& f, int node)
{
	if (!f.view) return false;
	for (size_t i = 0; i < f.view->selected_nodes.size(); ++i) if (f.view->selected_nodes[i] == node) return true;
	return false;
}

// The row that is in force on a tick: the last reached row whose tick is at or before it.
inline int RowAtTick(const std::vector<SNodeView>& rows, int tick)
{
	int best = -1;
	for (size_t i = 0; i < rows.size(); ++i) if (rows[i].reached && rows[i].tick >= 0 && rows[i].tick <= tick) best = (int)i;
	return best;
}

// The facts of the row with this node, valid for the model's document revision (a new revision
// forgets them all; the vectors keep their memory).
inline SWorldRowFacts& Facts(const IEditorModel& m, int node)
{
	SWorldState& s = Storage();
	if (!s.facts_valid || s.facts_revision != m.DocumentRevision())
	{
		s.facts_valid = true; s.facts_revision = m.DocumentRevision(); s.facts_path_revision = m.PathRevision();
		for (size_t i = 0; i < s.facts.size(); ++i) s.facts[i].yaw_known = s.facts[i].gate_known = s.facts[i].badges_known = false;
	}
	else if (s.facts_path_revision != m.PathRevision())
	{
		// The badges read the path too (a strafed jump the bot did not steer, spec X6).
		s.facts_path_revision = m.PathRevision();
		for (size_t i = 0; i < s.facts.size(); ++i) s.facts[i].badges_known = false;
	}
	const size_t k = node < 0 ? 0 : (size_t)node;
	if (k >= s.facts.size())
	{
		SWorldRowFacts none; none.yaw_known = none.gate_known = none.badges_known = false;
		s.facts.resize(k + 1, none);
	}
	return s.facts[k];
}

// The yaw() item of a row (the last one among its items), -1 when it has none.
inline int YawItemOf(const IEditorModel& m, const SNodeView& row, float* out_value)
{
	std::vector<int> items;
	ViewItems(m, row, items);
	int found = -1;
	for (size_t i = 0; i < items.size(); ++i)
	{
		const SItem& it = m.Document().items[items[i]];
		if (it.kind == eItemFunction && it.info.opcode == tasg::opYawAbsolute) { found = items[i]; if (out_value) *out_value = it.info.value; }
	}
	return found;
}

inline int YawItem(const IEditorModel& m, const SNodeView& row, float* out_value = 0)
{
	SWorldRowFacts& fact = Facts(m, row.node);
	if (!fact.yaw_known) { fact.yaw = 0; fact.yaw_item = YawItemOf(m, row, &fact.yaw); fact.yaw_known = true; }
	if (fact.yaw_item >= 0 && out_value) *out_value = fact.yaw;
	return fact.yaw_item;
}

// The yaw() item a yaw drag on a row sets (the world dial, the Alt drag and their bubble): the row's
// own (YawItem); for a plain row without one, the last yaw() of its node (RowYawItem, as the
// inspector's dial and the shell's keys), -1 when the node has none. On the plain row of a node a jump
// takes off from, that is the yaw of the take-off run: the yaw in force on the row's tick, which the
// jump row shows. A yaw() added to such a node joins that run too, so the row's own chips never hold
// it, and a drag that looked only there added one in every frame (play test F1 of 2026-11-20).
inline int DragYawItem(const IEditorModel& m, const SNodeView& row, float* out_value = 0)
{
	const int own = YawItem(m, row, out_value);
	if (own >= 0 || row.is_jump) return own;
	const int item = RowYawItem(m.Document(), row);
	if (item >= 0 && out_value) *out_value = m.Document().items[item].info.value;
	return item;
}

// The gate of a row: its zone wait item, or -1 for the start zone of the start row. FALSE when the row has no gate.
inline bool RowGateOf(const IEditorModel& m, const SNodeView& row, int& out_item, tasg::SZone& out_zone)
{
	if (row.is_jump) return false;
	const SDocument& doc = m.Document();
	if (row.node == 0)
	{
		if (!doc.header.has_start_zone) return false;
		out_item = -1; out_zone = doc.header.start_zone;
		return true;
	}
	std::vector<SNode> nodes; BuildNodes(doc, nodes);
	if (row.node < 0 || row.node >= (int)nodes.size()) return false;
	const int w = nodes[row.node].wait_item;
	if (w < 0 || doc.items[w].info.opcode != tasg::opWaitZone) return false;
	out_item = w; out_zone = doc.items[w].info.zone;
	return true;
}

inline bool RowGate(const IEditorModel& m, const SNodeView& row, int& out_item, tasg::SZone& out_zone)
{
	SWorldRowFacts& fact = Facts(m, row.node);
	if (!fact.gate_known) { fact.gate_item = -1; memset(&fact.zone, 0, sizeof(fact.zone)); fact.has_gate = RowGateOf(m, row, fact.gate_item, fact.zone); fact.gate_known = true; }
	if (!fact.has_gate) return false;
	out_item = fact.gate_item; out_zone = fact.zone;
	return true;
}

// What the next jump at or after a row does (X7: the bubble of a yaw drag).
inline void NextJump(const IEditorModel& m, const std::vector<SNodeView>& rows, int row, bool& out_has, float& out_length, int& out_landing)
{
	out_has = false; out_length = 0; out_landing = -1;
	for (size_t i = row < 0 ? 0 : (size_t)row; i < rows.size(); ++i)
	{
		const SNodeView& v = rows[i];
		if (!v.is_jump || !v.reached || v.tick < 0 || v.tick_landing < 0 || (size_t)v.tick_landing >= m.SampleCount()) continue;
		const SSample& a = m.Sample((size_t)v.tick);
		const SSample& b = m.Sample((size_t)v.tick_landing);
		const float dx = b.pos[0] - a.pos[0], dz = b.pos[2] - a.pos[2];
		out_has = true; out_length = sqrtf(dx * dx + dz * dz); out_landing = v.tick_landing;
		return;
	}
}

inline void OpenGroup(SFrameContext& f)
{
	SWorldState& s = Storage();
	if (s.group_open) return;
	f.model->BeginEditGroup();
	f.model->SetInteractive(true);
	s.group_open = true;
}

inline void CloseGroup(SFrameContext& f)
{
	SWorldState& s = Storage();
	if (!s.group_open) return;
	f.model->EndEditGroup();
	f.model->SetInteractive(false);
	s.group_open = false;
}

inline bool ApplyOne(SFrameContext& f, const SEdit& e)
{
	std::string error;
	if (f.model->Apply(e, &error)) return true;
	PanelToast(f, error.empty() ? std::string("the edit was refused") : error, 3);
	return false;
}

// A pill with text centred on (x, y_bottom - h / 2).
inline void Pill(ui::CDrawList& d, const SCam& cam, float cx, float bottom, const std::string& text_cp, ui::Color fill, ui::Color ink)
{
	const float h = Snap(cam.Px(kWorldPillH)), w = Snap(d.TextWidth(ui::eFontSmall, text_cp.c_str()) + 2 * cam.Px(kWorldPillPadX));
	ui::SRect r = ui::MakeRect(Snap(cx - w * 0.5f), Snap(bottom - h), w, h);
	// Kept inside the world's rectangle (its leader still points at the apex).
	const ui::SRect& world = cam.fr->world_rect;
	if (r.x1 > world.x1) { r.x0 -= r.x1 - world.x1; r.x1 = world.x1; }
	if (r.x0 < world.x0) { r.x1 += world.x0 - r.x0; r.x0 = world.x0; }
	d.RoundRect(r, h * 0.5f, fill);
	d.TextIn(ui::eFontSmall, r, 0, 0, ink, text_cp.c_str());
}

// A pill in a given rectangle (the jump labels, placed clear of the discs).
inline void PillIn(ui::CDrawList& d, const ui::SRect& r, const std::string& text_cp, ui::Color fill, ui::Color ink)
{
	const float h = r.y1 - r.y0;
	d.RoundRect(r, h * 0.5f, fill);
	d.TextIn(ui::eFontSmall, r, 0, 0, ink, text_cp.c_str());
}

inline bool Overlaps(const ui::SRect& a, const ui::SRect& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }

// The thrown projectiles (design 2026-11-27-tas-fire-zoom-prediction, 5.4): a throw's colour, the short
// name of a grenade's section on its pill, and whether a read record or flight differs from the one a
// view was made for (then its box and its pill are made again).
inline ui::Color ThrowColor(unsigned kind) { return kind == kThrowGrenade ? ui::kWorldGrenade : ui::kWorldBolt; }
inline std::string GrenadeShortName(const char* section)
{
	if (strcmp(section, "grenade_f1") == 0) return "F1";
	if (strcmp(section, "grenade_rgd5") == 0) return "RGD-5";
	return section[0] ? std::string(section) : std::string("grenade");
}
inline bool SameThrow(const SThrowView& a, const SThrowView& b)
{
	const SFlight& fa = a.f; const SFlight& fb = b.f;
	if (memcmp(&a.t, &b.t, sizeof(SThrow)) != 0 || fa.first_impact != fb.first_impact || fa.end_index != fb.end_index || fa.rests != fb.rests || fa.cut != fb.cut || fa.fuse_uncertain != fb.fuse_uncertain) return false;
	if (fa.end_pos.x != fb.end_pos.x || fa.end_pos.y != fb.end_pos.y || fa.end_pos.z != fb.end_pos.z || fa.points.size() != fb.points.size()) return false;
	return fa.points.empty() || memcmp(&fa.points[0], &fb.points[0], fa.points.size() * sizeof(SVec)) == 0;
}
inline void MakeThrowView(const SThrowView& v, SWorldThrowView& out)
{
	out.view = v;
	const SFlight& fl = v.f;
	out.lo = out.hi = fl.end_pos;
	for (size_t k = 0; k < fl.points.size(); ++k) { out.lo = Min(out.lo, fl.points[k]); out.hi = Max(out.hi, fl.points[k]); }
	// The blast ring around the end is drawn too: the box holds it. A cut grenade has not exploded at its end (it is in
	// flight there): only the small end ring is drawn.
	const float r = v.t.kind == kThrowGrenade && v.t.blast_r > 0 && !fl.cut ? v.t.blast_r : kWorldThrowImpactM;
	out.lo = Min(out.lo, V(fl.end_pos.x - r, fl.end_pos.y, fl.end_pos.z - r)); out.hi = Max(out.hi, V(fl.end_pos.x + r, fl.end_pos.y, fl.end_pos.z + r));
	char text[96];
	// A flight the run's end cut is still under way there: no end tick is named (design
	// 2026-11-27-tas-physics-prediction, 6.2).
	if (fl.cut) snprintf(text, sizeof(text), "%s%sin flight at the prediction's end", v.t.kind == kThrowGrenade ? GrenadeShortName(v.t.section).c_str() : "bolt", kDotUtf8);
	// An uncertain fuse (design 2026-12-08-tas-grenade-prediction, N4, N5): live can explode a few ticks earlier or later.
	else if (v.t.kind == kThrowGrenade && fl.fuse_uncertain) snprintf(text, sizeof(text), "%s%sexplodes at about tick %u (fuse uncertain)", GrenadeShortName(v.t.section).c_str(), kDotUtf8, fl.end_index);
	else if (v.t.kind == kThrowGrenade) snprintf(text, sizeof(text), "%s%sexplodes at tick %u", GrenadeShortName(v.t.section).c_str(), kDotUtf8, fl.end_index);
	// A bolt that comes to rest lands there; one that reaches its lifetime unrested (in the air, or still
	// sliding on a steep slope) is only removed by the game, so "lands" would name a landing that does not happen.
	else if (fl.rests) snprintf(text, sizeof(text), "bolt%slands at tick %u", kDotUtf8, fl.end_index);
	else snprintf(text, sizeof(text), "bolt%sremoved at tick %u", kDotUtf8, fl.end_index);
	Utf8ToCp1251(text, out.pill);
}

// How wide a row's badges are drawn (as the discs' drawing lays them out), without the gap before them.
inline float BadgesWidth(ui::CDrawList& d, const SCam& cam, const std::vector<SWorldBadge>& badges)
{
	const float bh = Snap(cam.Px(kWorldBadgeH));
	float w = 0;
	for (size_t b = 0; b < badges.size(); ++b)
	{
		const float content = badges[b].icon != ui::eIconCount ? bh - 2 : d.TextWidth(ui::eFontSmall, badges[b].text.c_str());
		const float bw = Snap(content + 2 * cam.Px(kWorldBadgePadX));
		w += (bw < bh ? bh : bw) + (b ? Snap(cam.Px(kWorldBadgeGap)) : 0.f);
	}
	return w;
}

// A dashed line on the screen.
inline void DashedLine(ui::CDrawList& d, float x0, float y0, float x1, float y1, float dash, float gap, float width, ui::Color c)
{
	const float dx = x1 - x0, dy = y1 - y0, length = sqrtf(dx * dx + dy * dy);
	if (length <= 0 || dash <= 0) return;
	for (float at = 0; at < length; at += dash + gap)
	{
		const float end = at + dash < length ? at + dash : length;
		d.Line(x0 + dx * at / length, y0 + dy * at / length, x0 + dx * end / length, y0 + dy * end / length, width, c);
	}
}

struct STrailPart {
	bool live; size_t from, to; int budget;
	size_t dashed_from;                  // the predicted part from here on is dashed (it differs from the live run); SIZE_MAX none
	bool green_edge;
	bool record;                         // keep the kept points in the state (the predicted path)
	size_t green_to;                     // the green edge ends at this tick (the tail the verification does not cover, review B-18); SIZE_MAX none
};

inline const SSample& TrailSample(const IEditorModel& m, bool live, size_t i) { return live ? m.LiveSample(i) : m.Sample(i); }

inline size_t PathCount(const IEditorModel& m, bool live) { return live ? m.LiveSampleCount() : m.SampleCount(); }
inline unsigned PathKey(const IEditorModel& m, bool live) { return live ? (unsigned)m.LiveSampleCount() : m.PathRevision(); }

// Builds the index of a path when its revision changed; TRUE when it was built. A live path that grew
// (the same first sample, more samples) is indexed by appending from where its index ended.
inline bool BuildIndex(const IEditorModel& m, bool live, SWorldPathIndex& ix)
{
	const size_t n = PathCount(m, live);
	const unsigned key = PathKey(m, live);
	if (ix.built && ix.count == n && ix.revision == key) return false;
	size_t from = 0;
	float length = 0;
	SVec last = V(0, 0, 0);
	if (live && ix.built && ix.count > 0 && n > ix.count)
	{
		// The same first sample and the same sample where the index ended: the run grew.
		const SVec first = PosOf(TrailSample(m, live, 0)), end = PosOf(TrailSample(m, live, ix.count - 1));
		if (first.x == ix.first.x && first.y == ix.first.y && first.z == ix.first.z && end.x == ix.last.x && end.y == ix.last.y && end.z == ix.last.z)
		{
			from = ix.count;
			length = ix.arc[from - 1];
			last = end;
		}
	}
	ix.built = true; ix.count = n; ix.revision = key;
	if (from == 0) { ++ix.runs; ix.first_notice = -1; if (n > 0) ix.first = PosOf(TrailSample(m, live, 0)); NoticeMarksBegin(ix.scan, ix.marks); }
	const size_t chunk = (size_t)kWorldChunkSamples, chunks = (n + chunk - 1) / chunk;
	ix.arc.resize(n); ix.walls.resize(n + 1); ix.bots.resize(n + 1);
	ix.chunk_lo.resize(chunks); ix.chunk_hi.resize(chunks); ix.chunk_len.resize(chunks);
	ix.walls[0] = ix.bots[0] = 0;
	for (size_t i = from; i < n; ++i)
	{
		const SSample& smp = TrailSample(m, live, i);
		const SVec p = PosOf(smp);
		const float step = i ? Length(Sub(p, last)) : 0.f;
		length += step;
		ix.arc[i] = length;
		ix.walls[i + 1] = ix.walls[i] + ((smp.contact & kSampleContactWall) ? 1u : 0u);
		ix.bots[i + 1] = ix.bots[i] + ((smp.flags & kSampleFlagBotSteers) ? 1u : 0u);
		if (ix.first_notice < 0 && (smp.notices & kNoticeLevelChanger)) ix.first_notice = (int)i;
		if (smp.notices) NoticeMarksAdd(ix.scan, (unsigned)i, smp.notices, ix.marks, smp.item, (smp.notices & (kNoticeNotPredicted | kNoticeZoneStrike | kNoticeBlast | kNoticeBlastHit)) ? m.MovedObjectName((unsigned)i).c_str() : 0);
		const size_t c = i / chunk;
		if (i % chunk == 0)
		{
			ix.chunk_lo[c] = ix.chunk_hi[c] = p; ix.chunk_len[c] = 0;
			if (c > 0) { ix.chunk_lo[c - 1] = Min(ix.chunk_lo[c - 1], p); ix.chunk_hi[c - 1] = Max(ix.chunk_hi[c - 1], p); ix.chunk_len[c - 1] += step; }
		}
		else { ix.chunk_lo[c] = Min(ix.chunk_lo[c], p); ix.chunk_hi[c] = Max(ix.chunk_hi[c], p); ix.chunk_len[c] += step; }
		last = p;
	}
	if (n > 0) ix.last = last;
	return true;
}

// FALSE when the box lies wholly outside one side of the view (widened by a margin in clip units).
inline bool BoxInView(const SMat4& vp, const SVec& lo, const SVec& hi, float margin_x, float margin_y)
{
	int outside[5] = { 0, 0, 0, 0, 0 };
	for (int k = 0; k < 8; ++k)
	{
		const float x = (k & 1) ? hi.x : lo.x, y = (k & 2) ? hi.y : lo.y, z = (k & 4) ? hi.z : lo.z;
		const float cx = x * vp.m[0] + y * vp.m[4] + z * vp.m[8] + vp.m[12];
		const float cy = x * vp.m[1] + y * vp.m[5] + z * vp.m[9] + vp.m[13];
		const float cw = x * vp.m[3] + y * vp.m[7] + z * vp.m[11] + vp.m[15];
		if (cx < -cw * (1 + margin_x)) ++outside[0];
		if (cx > cw * (1 + margin_x)) ++outside[1];
		if (cy < -cw * (1 + margin_y)) ++outside[2];
		if (cy > cw * (1 + margin_y)) ++outside[3];
		if (cw <= 0) ++outside[4];
	}
	for (int k = 0; k < 5; ++k) if (outside[k] == 8) return false;
	return true;
}

// The stride plan of a trail, for the main trail and the compared path's: per chunk c0 to c1 of
// kWorldChunkSamples (chunk c covers the samples from c * chunk to (c + 1) * chunk, limited to from
// and to - 1), stride[c - c0] is 0 for a chunk whose box (lo[c], hi[c]) lies outside the view, else
// a stride that keeps its points about kWorldMinStepPx apart on the screen at the box's nearest
// distance (len[c] is the chunk's length); the strides grow until the chunks read with them take at
// most budget points.
inline void PlanTrailStrides(const SCam& cam, const std::vector<SVec>& lo, const std::vector<SVec>& hi, const std::vector<float>& len, size_t c0, size_t c1, size_t from, size_t to, size_t budget, std::vector<unsigned>& stride)
{
	const float w = cam.fr->screen_w, h = cam.fr->screen_h, margin = cam.Px(kWorldCullMarginPx);
	const float px_per_m = cam.fr->proj.m[5] * h * 0.5f;          // screen pixels of a metre at the distance of one metre
	const size_t chunk = (size_t)kWorldChunkSamples;
	stride.resize(c1 - c0 + 1);
	size_t planned = 0;
	for (size_t c = c0; c <= c1; ++c)
	{
		unsigned& st = stride[c - c0];
		st = 0;
		if (!BoxInView(cam.vp, lo[c], hi[c], 2 * margin / w, 2 * margin / h)) continue;
		const SVec& l = lo[c]; const SVec& u = hi[c]; const SVec& e = cam.fr->eye;
		const SVec gap = V(e.x < l.x ? l.x - e.x : e.x > u.x ? e.x - u.x : 0, e.y < l.y ? l.y - e.y : e.y > u.y ? e.y - u.y : 0, e.z < l.z ? l.z - e.z : e.z > u.z ? e.z - u.z : 0);
		const float distance = Length(gap) > 0.05f ? Length(gap) : 0.05f;
		const size_t first = c * chunk > from ? c * chunk : from, last = (c + 1) * chunk < to - 1 ? (c + 1) * chunk : to - 1;
		const float spacing = last > first ? len[c] / (float)(last - first) : 0.f;
		float want = spacing > 1e-6f ? kWorldMinStepPx * distance / (px_per_m * spacing) : (float)chunk;
		if (want < 1) want = 1;
		if (want > (float)chunk) want = (float)chunk;
		st = (unsigned)want;
		planned += (last - first) / st + 2;
	}
	for (int attempt = 0; attempt < 4 && planned > budget; ++attempt)
	{
		const float grow = (float)planned / (float)budget;
		planned = 0;
		for (size_t c = c0; c <= c1; ++c)
		{
			unsigned& st = stride[c - c0];
			if (!st) continue;
			float want = ceilf(st * grow);
			if (want > (float)chunk) want = (float)chunk;
			st = (unsigned)want;
			const size_t first = c * chunk > from ? c * chunk : from, last = (c + 1) * chunk < to - 1 ? (c + 1) * chunk : to - 1;
			planned += (last - first) / st + 2;
		}
	}
}

// The samples of a part of a path that this frame uses, projected: chunks outside the view are
// skipped, each other chunk is read with a stride that keeps its points about kWorldMinStepPx apart
// on the screen at its nearest distance, and the strides grow until the frame reads at most
// kWorldTrailReadBudget samples (PlanTrailStrides). Every point is read from the model once.
inline void ProjectTrail(const IEditorModel& m, const SCam& cam, bool live, size_t from, size_t to, std::vector<SWorldTrailPoint>& out)
{
	SWorldState& s = Storage();
	const SWorldPathIndex& ix = s.path_index[live ? 1 : 0];
	out.clear();
	if (to > ix.count) to = ix.count;
	if (to <= from + 1) return;
	const float w = cam.fr->screen_w, h = cam.fr->screen_h, margin = cam.Px(kWorldCullMarginPx);
	const size_t chunk = (size_t)kWorldChunkSamples, c0 = from / chunk, c1 = (to - 1) / chunk;
	std::vector<unsigned>& stride = s.trail_stride;
	PlanTrailStrides(cam, ix.chunk_lo, ix.chunk_hi, ix.chunk_len, c0, c1, from, to, (size_t)kWorldTrailReadBudget, stride);
	bool gap = true;
	size_t previous = SIZE_MAX;
	for (size_t c = c0; c <= c1; ++c)
	{
		const unsigned st = stride[c - c0];
		if (!st) { gap = true; continue; }
		const size_t first = c * chunk > from ? c * chunk : from, last = (c + 1) * chunk < to - 1 ? (c + 1) * chunk : to - 1;
		for (size_t i = first; ; i += st)
		{
			if (i > last) i = last;
			if (i != previous)
			{
				const SSample& smp = TrailSample(m, live, i);
				SWorldTrailPoint p;
				p.tick = (unsigned)i; p.pos = PosOf(smp); p.speed = Horizontal(smp.vel); p.gap = gap ? 1 : 0; p.air = smp.airborne ? 1 : 0;
				p.ok = Project(cam.vp, p.pos, w, h, p.x, p.y, p.depth) && p.depth >= 0 ? 1 : 0;
				p.in = p.ok && p.x >= -margin && p.x <= w + margin && p.y >= -margin && p.y <= h + margin;
				out.push_back(p);
				previous = i; gap = false;
			}
			if (i == last) break;
		}
	}
}

// The compared path's trail (spec 13 Compare) by the main trail's stride rule: chunks of
// kWorldChunkSamples outside the view are skipped, each other chunk is read with a stride that keeps
// its points about kWorldMinStepPx apart on the screen at its nearest distance, and the strides grow
// until the frame takes at most kStatsTrailMaxPoints points (PlanTrailStrides, the main trail's
// plan). The chunks' bounds and lengths are kept for the comparison's generation.
inline void CompareTrail(CWorldDrawList& out, const SCam& cam, const CPath& other, unsigned generation)
{
	struct SIndex { bool valid; unsigned generation; size_t count; std::vector<SVec> lo, hi; std::vector<float> len; std::vector<unsigned> stride; };
	static SIndex ix;
	const size_t n = other.Size(), chunk = (size_t)kWorldChunkSamples;
	if (n < 2) return;
	const size_t chunks = (n - 2) / chunk + 1;           // chunk c covers the steps from c * chunk to (c + 1) * chunk, the last to n - 1
	if (!ix.valid || ix.generation != generation || ix.count != n)
	{
		ix.valid = true; ix.generation = generation; ix.count = n;
		ix.lo.resize(chunks); ix.hi.resize(chunks); ix.len.resize(chunks);
		for (size_t c = 0; c < chunks; ++c)
		{
			const size_t first = c * chunk, last = (c + 1) * chunk < n - 1 ? (c + 1) * chunk : n - 1;
			SVec lo = PosOf(other.At(first)), hi = lo;
			double len = 0;
			for (size_t i = first + 1; i <= last; ++i)
			{
				const SVec p = PosOf(other.At(i));
				lo = V(p.x < lo.x ? p.x : lo.x, p.y < lo.y ? p.y : lo.y, p.z < lo.z ? p.z : lo.z);
				hi = V(p.x > hi.x ? p.x : hi.x, p.y > hi.y ? p.y : hi.y, p.z > hi.z ? p.z : hi.z);
				len += Length(Sub(p, PosOf(other.At(i - 1))));
			}
			ix.lo[c] = lo; ix.hi[c] = hi; ix.len[c] = (float)len;
		}
	}
	PlanTrailStrides(cam, ix.lo, ix.hi, ix.len, 0, chunks - 1, 0, n, (size_t)kStatsTrailMaxPoints, ix.stride);
	const float px = cam.Px(kStatsTrailPx);
	for (size_t c = 0; c < chunks; ++c)
	{
		const unsigned st = ix.stride[c];
		if (!st) continue;
		const size_t first = c * chunk, last = (c + 1) * chunk < n - 1 ? (c + 1) * chunk : n - 1;
		for (size_t from = first; from < last; )
		{
			const size_t to = from + st < last ? from + st : last;
			Band2(out, cam, PosOf(other.At(from)), PosOf(other.At(to)), px, kStatsCompare, kStatsTrailSeeThrough);
			from = to;
		}
	}
}

// The parts of the trail this frame: the predicted path, and the live run where it differs.
// green_to: where the verified edge ends (after the script's finish when the game outside leaves
// lockstep there, review B-18), SIZE_MAX for the whole path.
inline void TrailParts(const IEditorModel& m, const SStatusView& status, STrailPart& predicted, STrailPart& live, bool& differs, size_t green_to = SIZE_MAX)
{
	const size_t count = m.SampleCount();
	const bool verified = VerifiesCurrentScript(status.verify);
	differs = status.verify == eVerifyDiffers && status.verify_tick < count && m.LiveSampleCount() > status.verify_tick;
	const STrailPart p = { false, 0, count, differs ? kWorldTrailBudget * 2 / 3 : kWorldTrailBudget, differs ? (size_t)status.verify_tick : SIZE_MAX, verified, true, green_to };
	const STrailPart l = { true, differs ? (size_t)status.verify_tick : 0, differs ? m.LiveSampleCount() : 0, kWorldTrailBudget - p.budget, SIZE_MAX, true, false, SIZE_MAX };
	predicted = p; live = l;
}

// One shape of a level changer as the world draws it: a box as it is; a sphere with the cube around it.
inline SWorldChangerShape ChangerShape(const SLevelChangerShape& sh)
{
	SWorldChangerShape out;
	out.box.center = V(sh.center[0], sh.center[1], sh.center[2]);
	out.box.half_axis[0] = V(sh.axis_x[0], sh.axis_x[1], sh.axis_x[2]);
	out.box.half_axis[1] = V(sh.axis_y[0], sh.axis_y[1], sh.axis_y[2]);
	out.box.half_axis[2] = V(sh.axis_z[0], sh.axis_z[1], sh.axis_z[2]);
	out.sphere = sh.sphere; out.radius = sh.sphere ? sh.radius : 0.f;
	if (out.sphere)
	{
		out.box.half_axis[0] = V(out.radius, 0, 0); out.box.half_axis[1] = V(0, out.radius, 0); out.box.half_axis[2] = V(0, 0, out.radius);
	}
	return out;
}

// The volume of a changer's shape (a box's half axes are those of the game's turned unit cube, so the
// volume is eight times their triple product).
inline float ChangerShapeVolume(const SWorldChangerShape& sh)
{
	if (sh.sphere) return 4.f / 3.f * kPi * sh.radius * sh.radius * sh.radius;
	return 8.f * fabsf(Dot(sh.box.half_axis[0], Cross(sh.box.half_axis[1], sh.box.half_axis[2])));
}

// The unit sphere of a changer's sphere, made once: kWorldSphereRings + 1 rings of latitude from the
// south pole to the north pole, each of kWorldSphereSegments + 1 points (the last one again the first).
inline const SVec* UnitSphere()
{
	static SVec dirs[(kWorldSphereRings + 1) * (kWorldSphereSegments + 1)];
	static bool made = false;
	if (!made)
	{
		for (int r = 0; r <= kWorldSphereRings; ++r)
		{
			const float lat = -0.5f * kPi + kPi * r / kWorldSphereRings, y = sinf(lat), ring = cosf(lat);
			for (int k = 0; k <= kWorldSphereSegments; ++k)
			{
				const float lon = 2 * kPi * (k % kWorldSphereSegments) / kWorldSphereSegments;
				dirs[r * (kWorldSphereSegments + 1) + k] = V(ring * cosf(lon), y, ring * sinf(lon));
			}
		}
		made = true;
	}
	return dirs;
}

// The filled surface of a sphere, in the way of BoxFaces: none when the camera stands inside it or
// within kWorldVolumeInsideM of it, none while its outline on the screen takes more than
// kWorldVolumeFillMaxScreen of the world view, and a quad only when its corners are in front of the camera.
inline void SphereFaces(CWorldDrawList& out, const SCam& cam, const SVec& center, float radius, ui::Color c)
{
	const float distance = Length(Sub(cam.fr->eye, center));
	if (distance <= radius + kWorldVolumeInsideM) return;
	const float view_area = ui::Width(cam.fr->world_rect) * ui::Height(cam.fr->world_rect);
	const float screen_r = radius / cam.MetresPerPixel(center);
	if (kPi * screen_r * screen_r > view_area * kWorldVolumeFillMaxScreen) return;
	const SVec* u = UnitSphere();
	const int n = kWorldSphereSegments + 1;
	for (int r = 0; r < kWorldSphereRings; ++r)
		for (int k = 0; k < kWorldSphereSegments; ++k)
		{
			const SVec p[4] = { Add(center, Scale(u[r * n + k], radius)), Add(center, Scale(u[r * n + k + 1], radius)),
				Add(center, Scale(u[(r + 1) * n + k + 1], radius)), Add(center, Scale(u[(r + 1) * n + k], radius)) };
			bool in_front = true;
			for (int i = 0; i < 4 && in_front; ++i) { float x, y, depth; in_front = Project(cam.vp, p[i], cam.fr->screen_w, cam.fr->screen_h, x, y, depth); }
			if (in_front) out.Quad(false, p[0], p[1], p[2], p[3], c);
		}
}

// The point of a sphere's outline: segment k of great circle g (0 the equator, 1 the circle through
// the poles in the x y plane, 2 the one in the z y plane).
inline SVec SphereCirclePoint(const SVec& center, float radius, int g, int k)
{
	const float a = 2 * kPi * (k % kWorldSphereSegments) / kWorldSphereSegments, ca = cosf(a) * radius, sa = sinf(a) * radius;
	return g == 0 ? V(center.x + ca, center.y, center.z + sa) : g == 1 ? V(center.x + ca, center.y + sa, center.z) : V(center.x, center.y + sa, center.z + ca);
}

// The outline of a sphere: its three great circles, drawn as BoxEdges draws a box's edges.
inline void SphereEdges(CWorldDrawList& out, const SCam& cam, const SVec& center, float radius, float px, ui::Color c, float see_alpha)
{
	for (int g = 0; g < 3; ++g)
		for (int k = 0; k < kWorldSphereSegments; ++k)
			Band2(out, cam, SphereCirclePoint(center, radius, g, k), SphereCirclePoint(center, radius, g, k + 1), px, c, see_alpha);
}

// Where a changer's label stands: above the shape as it is seen, at the screen point of its top (a
// box: the centre plus its second half axis) and the height of its highest corner (a sphere: of the
// highest point of its outline), never across it. FALSE when the top is behind the camera.
inline bool ChangerLabelAnchor(const SCam& cam, const SWorldChangerShape& sh, float& lx, float& ly)
{
	if (!cam.Screen(Add(sh.box.center, sh.box.half_axis[1]), lx, ly)) return false;
	if (sh.sphere)
	{
		for (int g = 0; g < 3; ++g)
			for (int k = 0; k < kWorldSphereSegments; ++k) { float x, y; if (cam.Screen(SphereCirclePoint(sh.box.center, sh.radius, g, k), x, y) && y < ly) ly = y; }
		return true;
	}
	SVec k[8]; Corners(sh.box, k);
	for (int i = 0; i < 8; ++i) { float x, y; if (cam.Screen(k[i], x, y) && y < ly) ly = y; }
	return true;
}

// The square of the distance from p to a box (0 inside it).
inline float BoxDistance2(const SBox& b, const SVec& p)
{
	const SVec d = Sub(p, b.center);
	float sum = 0;
	for (int k = 0; k < 3; ++k)
	{
		const float length2 = Dot(b.half_axis[k], b.half_axis[k]);
		if (length2 <= 0) continue;
		const float length = sqrtf(length2), out = fabsf(Dot(d, b.half_axis[k])) / length - length;
		if (out > 0) sum += out * out;
	}
	return sum;
}

// The square of the distance from p to a changer's shape (0 inside it).
inline float ChangerShapeDistance2(const SWorldChangerShape& sh, const SVec& p)
{
	if (!sh.sphere) return BoxDistance2(sh.box, p);
	const float out = Length(Sub(p, sh.box.center)) - sh.radius;
	return out > 0 ? out * out : 0.f;
}

// The contact with a level changer as the statistics show it (ChangerContact of the first notice of the
// predicted path's index, built for this frame, and of the live run's end at a changer) and the changer it
// is at: the one whose nearest shape is nearest to the contact's sample (the frozen world's sphere and
// the game's shape touch a changer from outside its shapes), and that shape, above which the time
// stands. The changer is looked for again only when the contact or the changers' views changed.
inline void ChangerContactOfFrame(const IEditorModel& m, const SStatusView& status, bool views_new)
{
	SWorldState& s = Storage();
	const SChangerContact c = ChangerContact(s.path_index[0].first_notice, status.live_changer_tick, status.verify);
	if (!views_new && c.tick == s.changer_contact_tick && c.live == s.changer_contact_live) return;
	s.changer_contact_tick = c.tick; s.changer_contact_live = c.live; s.changer_contact_at_start = c.at_start; s.changer_contact_at = -1; s.changer_contact_shape = -1;
	if (c.tick < 0 || (size_t)c.tick >= PathCount(m, c.live)) return;
	const SVec p = PosOf(TrailSample(m, c.live, (size_t)c.tick));
	float best = FLT_MAX;
	for (size_t i = 0; i < s.changers.size(); ++i)
		for (size_t k = 0; k < s.changers[i].shapes.size(); ++k)
		{
			const float d2 = ChangerShapeDistance2(s.changers[i].shapes[k], p);
			if (d2 < best) { best = d2; s.changer_contact_at = (int)i; s.changer_contact_shape = (int)k; }
		}
}

// Indexes the paths when they changed and projects the samples this frame uses (at the start of a
// frame, and again after an edit changed the path).
inline void PrepareTrail(const IEditorModel& m, const SCam& cam, bool force)
{
	SWorldState& s = Storage();
	const bool built0 = BuildIndex(m, false, s.path_index[0]);
	const bool built1 = BuildIndex(m, true, s.path_index[1]);
	if (!force && !built0 && !built1) return;
	SStatusView status; m.Status(status);
	STrailPart predicted, live; bool differs;
	TrailParts(m, status, predicted, live, differs);
	ProjectTrail(m, cam, false, predicted.from, predicted.to, s.trail_points[0]);
	if (differs) ProjectTrail(m, cam, true, live.from, live.to, s.trail_points[1]);
	else s.trail_points[1].clear();
}

// Where the samples of a pick are read: the model's predicted path, or the path a drag noted at its press.
struct SModelPositions { const IEditorModel* m; SVec operator()(size_t t) const { return PosOf(m->Sample(t)); } };
struct SNotedPositions { const SWorldState* s; SVec operator()(size_t t) const { const float* p = s->drag_samples[t - s->drag_samples_from].pos; return V(p[0], p[1], p[2]); } };
struct SNotedSamples { const SWorldState* s; const SWorldNotedSample& operator()(size_t t) const { return s->drag_samples[t - s->drag_samples_from]; } };

// Whether the actor moves on sample t: its place differs from the one tick before or after it by at
// least kWorldSnapMoveM.
template <class TPositions> inline bool SampleMoves(const TPositions& pos, size_t t, size_t count)
{
	const SVec p = pos(t);
	if (t > 0) { const SVec q = pos(t - 1); if (Dot(Sub(p, q), Sub(p, q)) >= kWorldSnapMoveM * kWorldSnapMoveM) return true; }
	if (t + 1 < count) { const SVec q = pos(t + 1); if (Dot(Sub(p, q), Sub(p, q)) >= kWorldSnapMoveM * kWorldSnapMoveM) return true; }
	return false;
}

// The tick of the path nearest to (x, y) on the screen within max_px (the nearer to the camera on a
// tie), -1 none: it looks at the projected points pts, then at the samples (pos(t)) between the best
// one and its neighbours in the list. With moving_count > 0 (the number of samples) only a sample on
// which the actor moves counts (SampleMoves).
template <class TPositions> inline int PickTickIn(const std::vector<SWorldTrailPoint>& pts, const TPositions& pos, const SCam& cam, float x, float y, float max_px, size_t moving_count = 0)
{
	int best = -1; float best_d2 = max_px * max_px, best_depth = FLT_MAX;
	for (size_t i = 0; i < pts.size(); ++i)
	{
		const SWorldTrailPoint& p = pts[i];
		if (!p.ok) continue;
		if (moving_count && !SampleMoves(pos, p.tick, moving_count)) continue;
		const float d2 = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y);
		if (d2 > best_d2 || (d2 == best_d2 && p.depth >= best_depth)) continue;
		best = (int)i; best_d2 = d2; best_depth = p.depth;
	}
	if (best < 0)
	{
		// Between two projected points the path can pass the pointer (a long stride): look between
		// the points whose stretch passes nearest.
		float near_d2 = max_px * max_px;
		for (size_t i = 1; i < pts.size(); ++i)
		{
			const SWorldTrailPoint& a = pts[i - 1]; const SWorldTrailPoint& b = pts[i];
			if (b.gap || !a.ok || !b.ok || b.tick - a.tick < 2) continue;
			if (moving_count) { const SVec pa = pos(a.tick), pb = pos(b.tick); if (Dot(Sub(pb, pa), Sub(pb, pa)) < kWorldSnapMoveM * kWorldSnapMoveM) continue; }
			const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
			float u = l2 > 0 ? ((x - a.x) * dx + (y - a.y) * dy) / l2 : 0;
			u = u < 0 ? 0 : u > 1 ? 1 : u;
			const float ex = a.x + dx * u - x, ey = a.y + dy * u - y;
			if (ex * ex + ey * ey < near_d2) { near_d2 = ex * ex + ey * ey; best = (int)i; }
		}
		if (best < 0) return -1;
		best_d2 = max_px * max_px;
		const size_t lo = pts[best - 1].tick, hi = pts[best].tick;
		int found = -1;
		const size_t step = (hi - lo) / (size_t)kWorldPickRefineSamples + 1;
		for (size_t t = lo; t <= hi; t += step)
		{
			float px, py, depth;
			if (moving_count && !SampleMoves(pos, t, moving_count)) continue;
			if (!Project(cam.vp, pos(t), cam.fr->screen_w, cam.fr->screen_h, px, py, depth) || depth < 0) continue;
			const float d2 = (px - x) * (px - x) + (py - y) * (py - y);
			if (d2 > best_d2 || (d2 == best_d2 && depth >= best_depth)) continue;
			found = (int)t; best_d2 = d2; best_depth = depth;
		}
		return found;
	}
	const size_t lo = best > 0 && !pts[best].gap ? pts[best - 1].tick : pts[best].tick;
	const size_t hi = (size_t)best + 1 < pts.size() && !pts[best + 1].gap ? pts[best + 1].tick : pts[best].tick;
	int found = (int)pts[best].tick;
	if (hi > lo + 1)
	{
		const size_t step = (hi - lo) / (size_t)kWorldPickRefineSamples + 1;
		for (size_t t = lo + 1; t < hi; t += step)
		{
			if (t == pts[best].tick) continue;
			if (moving_count && !SampleMoves(pos, t, moving_count)) continue;
			float px, py, depth;
			if (!Project(cam.vp, pos(t), cam.fr->screen_w, cam.fr->screen_h, px, py, depth) || depth < 0) continue;
			const float d2 = (px - x) * (px - x) + (py - y) * (py - y);
			if (d2 > best_d2 || (d2 == best_d2 && depth >= best_depth)) continue;
			found = (int)t; best_d2 = d2; best_depth = depth;
		}
	}
	return found;
}

// Whether the pointer (x, y) is beside the stretch of moving samples that sample t belongs to, not
// ahead of its end or behind its beginning: t is an inner sample of a stretch (moving samples on both
// sides), or the first or last of a stretch of at least three samples with the foot of the pointer on
// the end segment within it (on the screen).
inline bool PointerBesideStretch(const IEditorModel& m, const SCam& cam, size_t t, float x, float y)
{
	const size_t count = m.SampleCount();
	const SModelPositions pos = { &m };
	const bool before = t > 0 && SampleMoves(pos, t - 1, count);
	const bool after = t + 1 < count && SampleMoves(pos, t + 1, count);
	if (before && after) return true;
	size_t n;
	if (after && t + 2 < count && SampleMoves(pos, t + 2, count)) n = t + 1;          // first of a stretch
	else if (before && t > 1 && SampleMoves(pos, t - 2, count)) n = t - 1;            // last of a stretch
	else return false;                                                                  // a stretch of fewer than three samples
	float ex, ey, ed, nx, ny, nd;
	if (!Project(cam.vp, pos(t), cam.fr->screen_w, cam.fr->screen_h, ex, ey, ed) || ed < 0) return false;
	if (!Project(cam.vp, pos(n), cam.fr->screen_w, cam.fr->screen_h, nx, ny, nd) || nd < 0) return false;
	const float dx = nx - ex, dy = ny - ey, l2 = dx * dx + dy * dy;
	if (l2 <= 0) return false;
	const float u = ((x - ex) * dx + (y - ey) * dy) / l2;
	return u >= 0 && u <= 1;
}

// The sample of the predicted path nearest to (x, y) on the screen within max_px, -1 none: PickTickIn
// over the points projected this frame. With moving_only, the nearest sample on which the actor moves,
// and only when the pointer is beside its stretch (PointerBesideStretch), else -1.
inline int PickTick(const IEditorModel& m, const SCam& cam, float x, float y, float max_px, bool moving_only = false)
{
	const SModelPositions pos = { &m };
	const int t = PickTickIn(Storage().trail_points[0], pos, cam, x, y, max_px, moving_only ? m.SampleCount() : 0);
	if (moving_only && t >= 0 && !PointerBesideStretch(m, cam, (size_t)t, x, y)) return -1;
	return t;
}

// The place of a row on the path: its sample, or, for the row a yaw drag (the world dial, Alt) turns,
// the place noted at the press (the session cuts the path in the frame after each change of the drag).
// FALSE when the row has no place.
inline bool RowPlace(const IEditorModel& m, const SNodeView& v, SVec& out)
{
	const SWorldState& s = Storage();
	if ((s.drag == eWorldDragDial || s.drag == eWorldDragAlt) && s.drag_center_known && s.drag_row == v.node) { out = s.drag_center; return true; }
	if (!v.reached || v.tick < 0 || (size_t)v.tick >= m.SampleCount()) return false;
	out = PosOf(m.Sample((size_t)v.tick));
	return true;
}

inline bool Candidate(const std::vector<SWorldTrailPoint>& p, size_t i)
{
	if (!p[i].ok) return false;
	if (p[i].in) return true;
	if (i > 0 && !p[i].gap && p[i - 1].in) return true;
	return i + 1 < p.size() && !p[i + 1].gap && p[i + 1].in;
}

inline void Trail(SFrameContext& f, const SCam& cam, CWorldDrawList& out, const STrailPart& part, size_t pale_from, size_t pale_to)
{
	using namespace ui;
	SWorldState& s = Storage();
	const IEditorModel& m = *f.model;
	const int which = part.live ? 1 : 0;
	const std::vector<SWorldTrailPoint>& pts = s.trail_points[which];
	const SWorldPathIndex& ix = s.path_index[which];
	if (part.to <= part.from + 1 || pts.size() < 2) return;
	const size_t n = pts.size();
	const size_t to = part.to < ix.count ? part.to : ix.count;
	const bool any_bot = ix.bots[to] > ix.bots[part.from];
	SStatusView status; m.Status(status);
	const bool amber = !part.live && status.unvouched_from != UINT_MAX && status.unvouched_from < part.to;
	const int edges = (any_bot ? 1 : 0) + (amber ? 1 : 0) + (part.green_edge ? 1 : 0);
	const int cost = 36 + 6 * edges;         // halo 12, dark rim 6, core 6 + 6, curtain 6 in the air, and 6 per edge

	std::vector<int>& kept = s.trail_kept;
	std::vector<int>& runs = s.trail_run_starts;
	float step = kWorldMinStepPx;
	for (int attempt = 0; attempt < kWorldThinAttempts; ++attempt)
	{
		kept.clear(); runs.clear();
		bool open = false; float lx = 0, ly = 0;
		for (size_t i = 0; i < n; ++i)
		{
			if (pts[i].gap) open = false;
			if (!Candidate(pts, i)) { open = false; continue; }
			const bool run_ends = i + 1 >= n || pts[i + 1].gap || !Candidate(pts, i + 1);
			if (!open) { runs.push_back((int)kept.size()); kept.push_back((int)i); open = true; lx = pts[i].x; ly = pts[i].y; continue; }
			const float d = sqrtf((pts[i].x - lx) * (pts[i].x - lx) + (pts[i].y - ly) * (pts[i].y - ly));
			if (d >= step) { kept.push_back((int)i); lx = pts[i].x; ly = pts[i].y; }
			else if (run_ends && (int)kept.size() - runs.back() >= 2)
			{
				// The run's own end replaces its last kept point when it is still far enough from the one before.
				const SWorldTrailPoint& before = pts[kept[kept.size() - 2]];
				const float d2 = sqrtf((pts[i].x - before.x) * (pts[i].x - before.x) + (pts[i].y - before.y) * (pts[i].y - before.y));
				if (d2 >= step) { kept.back() = (int)i; lx = pts[i].x; ly = pts[i].y; }
			}
		}
		const long long segments = (long long)kept.size() - (long long)runs.size();
		if (segments * cost <= part.budget) break;
		step *= kWorldThinGrow * (float)(segments * cost) / (float)part.budget;
	}
	if (part.record)
	{
		s.trail_runs.assign(runs.begin(), runs.end());
		s.trail_xy.resize(kept.size() * 2);
		for (size_t k = 0; k < kept.size(); ++k) { s.trail_xy[k * 2] = pts[kept[k]].x; s.trail_xy[k * 2 + 1] = pts[kept[k]].y; }
	}

	// Colours and the flow of play: dashes at the path's length from sample 0 minus the phase that
	// BuildWorld adds up frame by frame (a change of speed never makes them jump).
	const bool playing = m.Playing();
	const float flow = s.flow_phase;
	const size_t simulated = m.SimulatedTo();
	const float trail_rim = cam.Px(kWorldTrailRimPx) < 1 ? 1 : cam.Px(kWorldTrailRimPx);
	const float core = cam.Px(kWorldTrailPx), halo = cam.Px(kWorldHaloPx), edge = cam.Px(kWorldEdgePx), bot = cam.Px(kWorldBotPx) < 1 ? 1 : cam.Px(kWorldBotPx);
	const float offset = core * 0.5f + cam.Px(kWorldEdgeOffsetPx);
	for (size_t r = 0; r < runs.size(); ++r)
	{
		const size_t first = (size_t)runs[r], end = r + 1 < runs.size() ? (size_t)runs[r + 1] : kept.size();
		float ground_y = first < end ? pts[kept[first]].pos.y : 0.f;
		for (size_t k = first; k + 1 < end; ++k)
		{
			const SWorldTrailPoint& pa = pts[kept[k]];
			const SWorldTrailPoint& pb = pts[kept[k + 1]];
			const size_t ia = pa.tick, ib = pb.tick;
			const SVec a = pa.pos, b = pb.pos;
			const float arc_a = ix.arc[ia], arc_b = ix.arc[ib];
			if (ia >= part.dashed_from && ((int)floorf(arc_a / kWorldDiffDashM) & 1)) continue;
			// A drawn stretch stands for every sample it covers: red when any of them touched a wall,
			// the bot line when any was steered by the bot, amber from the first unvouched tick on.
			const bool wall = ix.walls[ib + 1] > ix.walls[ia];
			const bool steered = ix.bots[ib + 1] > ix.bots[ia];
			Color ca = wall ? kError : SpeedColor(pa.speed);
			Color cb = wall ? kError : SpeedColor(pb.speed);
			const Color base_a = ca, base_b = cb;
			float glow_a = 1, glow_b = 1;
			bool dash = false, dark_a = false, dark_b = false;
			if (playing)
			{
				// A dash is told apart by width as well as brightness (a bright trail cannot get brighter).
				const float mid = (arc_a + arc_b) * 0.5f - flow;
				const float phase = mid - floorf(mid / (kWorldFlowDashM * 2)) * (kWorldFlowDashM * 2);
				// A dash moves away from its base colour: a light colour (the near-white run, peach) darkens
				// and its halo keeps the base colour; the others lighten, halo and all.
				if (phase < kWorldFlowDashM)
				{
					dash = true; glow_a = glow_b = kWorldFlowGlow;
					dark_a = FlowLuma(ca) > kWorldFlowLightLuma; dark_b = FlowLuma(cb) > kWorldFlowLightLuma;
					ca = Mix(ca, dark_a ? kOnAccent : kWhite, kWorldFlowLift);
					cb = Mix(cb, dark_b ? kOnAccent : kWhite, kWorldFlowLift);
				}
			}
			float alpha = 1, halo_part = 1;
			if (!part.live && ia >= simulated) alpha *= kWorldOldAlpha;
			// Outside the selected row's stretch the core is slightly paler and the halo nearly gone:
			// the stretch glows, the rest is a clean line.
			if (pale_from != SIZE_MAX && (ia < pale_from || ia >= pale_to)) { alpha *= kWorldPaleAlpha; halo_part = kWorldPaleHaloAlpha; }
			ca = WithAlpha(ca, alpha); cb = WithAlpha(cb, alpha);
			// Halo: soft towards its sides.
			const SVec side = Across(cam, a, b);
			if (Length(side) == 0) continue;
			const SVec ha = Scale(side, halo * 0.5f * cam.MetresPerPixel(a)), hb = Scale(side, halo * 0.5f * cam.MetresPerPixel(b));
			const Color halo_a = dark_a ? WithAlpha(base_a, alpha) : ca, halo_b = dark_b ? WithAlpha(base_b, alpha) : cb;
			const Color hca = WithAlpha(halo_a, kWorldHaloAlpha * glow_a * halo_part), hcb = WithAlpha(halo_b, kWorldHaloAlpha * glow_b * halo_part), none_a = WithAlpha(halo_a, 0), none_b = WithAlpha(halo_b, 0);
			out.QuadColors(false, Sub(a, ha), Sub(b, hb), b, a, none_a, none_b, hcb, hca);
			out.QuadColors(false, a, b, Add(b, hb), Add(a, ha), hca, hcb, none_b, none_a);
			// The core: depth-tested, then see-through.
			const float core_w = dash ? core * kWorldFlowDashWidth : core;
			// A dark rim under the core keeps it apart from bright ground; the halo carries it on dark ground.
			Band(out, false, cam, a, b, core_w + trail_rim * 2, WithAlpha(kWorldTrailRim, alpha), WithAlpha(kWorldTrailRim, alpha));
			// A jump hangs a faint curtain from its arc down to the ground it left, so that height reads at a glance.
			if (!pa.air) ground_y = a.y;
			if ((pa.air || pb.air) && (a.y > ground_y || b.y > ground_y))
			{
				SVec ga = a, gb = b; ga.y = ground_y; gb.y = ground_y;
				out.QuadColors(false, a, b, gb, ga, WithAlpha(ca, kWorldCurtainTop), WithAlpha(cb, kWorldCurtainTop), WithAlpha(cb, kWorldCurtainBottom), WithAlpha(ca, kWorldCurtainBottom));
			}
			Band(out, false, cam, a, b, core_w, ca, cb);
			Band(out, true, cam, a, b, core_w, WithAlpha(ca, kWorldSeeThrough), WithAlpha(cb, kWorldSeeThrough));
			// Edges.
			if (any_bot && steered) Band(out, false, cam, a, b, bot, WithAlpha(kWorldBot, alpha), WithAlpha(kWorldBot, alpha));
			const SVec oa = Scale(side, offset * cam.MetresPerPixel(a)), ob = Scale(side, offset * cam.MetresPerPixel(b));
			if (amber && ib >= status.unvouched_from) Band(out, false, cam, Add(a, oa), Add(b, ob), edge, WithAlpha(kWarning, alpha), WithAlpha(kWarning, alpha));
			if (part.green_edge && ia < part.green_to) Band(out, false, cam, Sub(a, oa), Sub(b, ob), edge, WithAlpha(kWorldLive, alpha), WithAlpha(kWorldLive, alpha));
		}
	}

	// A dot per tick where consecutive samples stand more than kWorldTickDotPx apart on the screen
	// (only where every sample was projected: the stride there is one).
	CDrawList& d = f.c->Draw();
	const float apart2 = cam.Px(kWorldTickDotPx) * cam.Px(kWorldTickDotPx), dot = cam.Px(kWorldTickDotR), rim = cam.Px(kWorldTickDotRimPx);
	for (size_t i = 0; i < n && s.trail_dots < (size_t)kWorldTickDotMax; ++i)
	{
		const SWorldTrailPoint& p = pts[i];
		if (!p.ok || !p.in) continue;
		bool far_apart = false;
		if (i > 0 && !p.gap && pts[i - 1].ok && pts[i - 1].tick + 1 == p.tick)
			far_apart = (p.x - pts[i - 1].x) * (p.x - pts[i - 1].x) + (p.y - pts[i - 1].y) * (p.y - pts[i - 1].y) > apart2;
		if (!far_apart && i + 1 < n && !pts[i + 1].gap && pts[i + 1].ok && pts[i + 1].tick == p.tick + 1)
			far_apart = (p.x - pts[i + 1].x) * (p.x - pts[i + 1].x) + (p.y - pts[i + 1].y) * (p.y - pts[i + 1].y) > apart2;
		if (!far_apart || p.tick < part.from || p.tick >= to) continue;
		if (p.tick >= part.dashed_from && ((int)floorf(ix.arc[p.tick] / kWorldDiffDashM) & 1)) continue;
		float alpha = 1;
		if (!part.live && p.tick >= simulated) alpha *= kWorldOldAlpha;
		if (pale_from != SIZE_MAX && (p.tick < pale_from || p.tick >= pale_to)) alpha *= kWorldPaleAlpha;
		const Color c = ix.walls[p.tick + 1] > ix.walls[p.tick] ? kError : SpeedColor(p.speed);
		d.Circle(p.x, p.y, dot + rim, WithAlpha(kWorldTickDotRim, alpha));
		d.Circle(p.x, p.y, dot, WithAlpha(c, alpha));
		++s.trail_dots;
	}
}

// A placement of a palette element at a point of the world (spec X5).
struct SPlace {
	bool valid; bool on_node; int node;                  // on_node: on the disc of that row
	std::vector<SEdit> edits;
	bool ghost; tasg::SZone zone;                        // a ghost gate where it will stand
	int trail_tick;                                      // the trail's sample it lands on, -1 away from the trail
	bool after_jump;                                     // the pointer's tick was inside a jump: trail_tick is that jump's end
	bool into_jump;                                      // the element goes into a jump's air (STickPlace::into_jump)
	int select_node; bool select_jump;                   // the row to select afterwards: node, or the jump whose take-off node it is
	bool pending;                                        // nothing placed: the path at the tick is still being simulated (STickPlace::pending)
	bool stopped;                                        // ... and nothing simulates it: the work range ends before the tick (STickPlace::stopped)
	const char* refused;                                 // nothing placed: it would move what follows (STickPlace::refused, the toast's text); 0 none
	bool start_lead;                                     // a jump on the start, with its lead (StartJumpEdits)
};

inline bool MakesGate(int element)
{
	if (element == eElSplit || element == eElReference || element == eElRuler) return false;
	return !ElementIsTrigger(element) || element == eElGate;
}

inline bool IsJumpElement(int element) { return element == eElJump || element == eElStrafeJump || element == eElJumpChain; }

inline int DiscAt(const SWorldState& s, float x, float y, float radius)
{
	int best = -1; float best_d2 = radius * radius;
	for (size_t i = 0; i < s.disc_nodes.size(); ++i)
	{
		const float dx = s.disc_xy[i * 2] - x, dy = s.disc_xy[i * 2 + 1] - y, d2 = dx * dx + dy * dy;
		if (d2 <= best_d2) { best_d2 = d2; best = (int)i; }
	}
	return best;
}

inline void PlanPlace(SFrameContext& f, const SCam& cam, IWorldQuery& query, int element, float x, float y, SPlace& out)
{
	out.valid = false; out.on_node = false; out.node = -1; out.edits.clear(); out.ghost = false; out.trail_tick = -1; out.select_node = -1; out.select_jump = false; out.after_jump = false; out.into_jump = false; out.pending = false; out.stopped = false; out.refused = 0; out.start_lead = false;
	const IEditorModel& m = *f.model;
	const SDocument& doc = m.Document();
	std::vector<SNode> doc_nodes; BuildNodes(doc, doc_nodes);
	if (doc_nodes.empty()) return;
	const int ambient = m.AmbientStrafebot();
	const SWorldState& s = Storage();
	const int disc = DiscAt(s, x, y, cam.Px(kWorldDiscR + kWorldHitPadPx));
	if (disc >= 0)
	{
		out.on_node = true; out.node = s.disc_nodes[disc];
		out.start_lead = StartJumpEdits(m, *f.view, element, out.node, out.edits);
		if (!out.start_lead) ElementEditsOnNode(element, doc, out.node, *f.view, ambient, out.edits);
		if (ElementIsTrigger(element)) out.select_node = ElementInsertedAfter(doc, out.node) + 1;
		else if (IsJumpElement(element)) { out.select_node = out.start_lead ? 1 : ElementInsertedAfter(doc, out.node); out.select_jump = true; }
		out.valid = !out.edits.empty();
		return;
	}
	SVec o, d;
	cam.Ray(x, y, o, d);
	const SDocTicks dt(m);
	const int last = (int)doc_nodes.size() - 1;
	int after = -1;
	float shape[3], path_yaw = 0;
	SVec foot;
	int t = PickTick(m, cam, x, y, cam.Px(kWorldTrailPickPx));
	// Path snapping: a drop within kWorldSnapPathPx of the trail lands on the nearest sample on which the
	// actor moves, as one on the trail does (the trail is drawn see-through, so the ray often meets a roof
	// first); a path that stands, or a pointer ahead of a stretch's end or behind its beginning, takes no drop.
	if (t < 0 && f.view->snap_on && f.view->snap == eSnapPath) t = PickTick(m, cam, x, y, cam.Px(kWorldSnapPathPx), true);
	// On the trail: the one insertion at a tick (PlaceAtTickEdits), as T, Y and the timeline place.
	if (t >= 0)
	{
		STickPlace tp;
		if (!PlaceAtTickEdits(m, *f.view, element, t, tp)) { out.pending = tp.pending; out.stopped = tp.stopped; out.refused = tp.refused; return; }
		out.edits = tp.edits; out.trail_tick = tp.tick; out.after_jump = tp.after_jump; out.into_jump = tp.into_jump;
		out.ghost = tp.gate; out.zone = tp.zone;
		if (element != eElSplit && element != eElReference) { out.select_node = tp.select_node; out.select_jump = tp.select_jump; }
		out.valid = !out.edits.empty();
		return;
	}
	else
	{
		const int row = SelectedRow(f);
		after = row >= 0 ? (*f.nodes)[row].node : -1;
		const float origin[3] = { o.x, o.y, o.z }, direction[3] = { d.x, d.y, d.z };
		float distance = 0, normal[3];
		foot = query.RayLevel(origin, direction, kWorldRayProbeM, distance, normal) ? Add(o, Scale(d, distance)) : Add(o, Scale(d, kWorldDropDistanceM));
		const int near_tick = PickTick(m, cam, x, y, cam.Px(kWorldPathNearPx));
		if (near_tick >= 0) PathTangentYaw(m, (size_t)near_tick, path_yaw);
		else
		{
			// No path to snap to: the gate faces the actor (its thin axis along the line to it).
			SVec actor = cam.fr->eye;
			if (m.SampleCount()) actor = PosOf(m.Sample(m.Playhead() < m.SampleCount() ? m.Playhead() : m.SampleCount() - 1));
			path_yaw = YawFromDirection(foot.x - actor.x, foot.z - actor.z);
		}
	}
	path_yaw = RoundDerivedAngle(path_yaw);          // in tenths of a degree, as derived yaws are written (kDerivedAngleDecimals)
	const int base_node = after < 0 ? last : after;
	ElementGateShapeBefore(doc, base_node, shape);
	const float center[3] = { Round3(foot.x), Round3(foot.y + shape[1]), Round3(foot.z) };
	ElementEditsInWorld(element, doc, after, center, path_yaw, *f.view, ambient, out.edits);
	out.ghost = MakesGate(element);
	out.zone = ElementGateZone(center, shape, -path_yaw, 0.f);
	if (element != eElSplit && element != eElReference)
	{
		out.select_node = ElementInsertedAfter(doc, base_node) + 1;
		out.select_jump = IsJumpElement(element);
	}
	out.valid = !out.edits.empty();
}

// Where a ruler's point goes (spec X15): snapped as the snap mode says. Path snap: the trail's
// sample under the pointer when there is one; otherwise the level under the pointer; grid snap
// rounds x and z to the grid step.
// The preview of a dragged or armed element (where it would land), planned again only when the
// pointer, the element, the camera, the document, the path or the jump options changed: a steady
// frame does not build the document's nodes and edits again.
struct SPreviewCache { bool valid; float key[32]; SPlace place; };
inline SPreviewCache& PreviewCache() { static SPreviewCache c; return c; }

inline const SPlace& PreviewPlace(SFrameContext& f, const SCam& cam, IWorldQuery& query, bool placing, int element, float x, float y)
{
	SPreviewCache& pc = PreviewCache();
	if (!placing)
	{
		pc.valid = false;
		pc.place.valid = false; pc.place.ghost = false; pc.place.on_node = false; pc.place.trail_tick = -1; pc.place.after_jump = false; pc.place.into_jump = false; pc.place.pending = false; pc.place.stopped = false; pc.place.refused = 0; pc.place.start_lead = false;
		return pc.place;
	}
	const IEditorModel& m = *f.model;
	const SViewState& v = *f.view;
	float key[32];
	for (int k = 0; k < 16; ++k) key[k] = cam.vp.m[k];
	key[16] = cam.fr->screen_w; key[17] = cam.fr->screen_h; key[18] = f.c->Scale();
	// The revisions by their bits, not as floats (beyond 2^24 two neighbouring revisions are one float).
	{ const unsigned rev[2] = { m.PathRevision(), m.DocumentRevision() }; memcpy(&key[19], rev, sizeof(rev)); }
	key[21] = (float)element; key[22] = x; key[23] = y;
	key[24] = (float)v.jump_keys; key[25] = (float)v.jump_side; key[26] = v.jump_keys_this_jump_only ? 1.f : 0.f; key[27] = (float)m.AmbientStrafebot();
	key[28] = (float)f.nodes->size(); key[29] = (float)SelectedRow(f);
	key[30] = v.snap_on ? 1.f : 0.f; key[31] = (float)v.snap;           // PlanPlace reads the snap mode
	if (pc.valid && memcmp(key, pc.key, sizeof(key)) == 0) return pc.place;
	PlanPlace(f, cam, query, element, x, y, pc.place);
	memcpy(pc.key, key, sizeof(key)); pc.valid = true;
	return pc.place;
}

inline bool RulerPoint(SFrameContext& f, const SCam& cam, IWorldQuery& query, float x, float y, SVec& out)
{
	const IEditorModel& m = *f.model;
	SVec o, d;
	cam.Ray(x, y, o, d);
	const bool snap = f.view->snap_on;
	if (snap && f.view->snap == eSnapPath)
	{
		const int t = PickTick(m, cam, x, y, cam.Px(kWorldTrailPickPx));
		if (t >= 0) { out = PosOf(m.Sample((size_t)t)); return true; }
	}
	const float origin[3] = { o.x, o.y, o.z }, direction[3] = { d.x, d.y, d.z };
	float distance = 0, normal[3];
	if (!query.RayLevel(origin, direction, kWorldRayProbeM, distance, normal)) return false;
	out = Add(o, Scale(d, distance));
	if (snap && f.view->snap == eSnapGrid && f.view->grid_step > 0)
	{
		out.x = floorf(out.x / f.view->grid_step + 0.5f) * f.view->grid_step;
		out.z = floorf(out.z / f.view->grid_step + 0.5f) * f.view->grid_step;
	}
	return true;
}

inline void Place(SFrameContext& f, const SPlace& p)
{
	if (!p.valid) { if (p.pending) PanelToast(f, p.stopped ? kPlaceStoppedText : kPlacePendingText, 0); else if (p.refused) PanelToast(f, p.refused, 2); return; }
	const int placed_row = ApplyElementEdits(f, p.edits);          // also opens a free-text item's field
	if (placed_row == -2) return;
	if (p.start_lead) PanelToast(f, kStartJumpLeadText, 0);
	if (p.into_jump) PanelToast(f, kPlaceIntoJumpText, 0);
	BuildNodeViews(*f.model, *f.nodes);
	int select = placed_row;
	for (size_t i = 0; i < f.nodes->size() && select < 0 && p.select_node >= 0; ++i)
	{
		const SNodeView& v = (*f.nodes)[i];
		if (p.select_jump ? (v.is_jump && v.takeoff_node == p.select_node) : (!v.is_jump && v.node == p.select_node)) select = v.node;
	}
	if (select < 0) return;
	f.view->selected_nodes.assign(1, select);
	SWorldState& s = Storage();
	s.placed_node = select; s.placed_time = f.c->Input().time;
}

// What a click picks: the row of a disc, of a gate, of the trail's tick in force; -1 nothing.
// out_disc: the disc that was hit, -1 none.
inline int Pick(SFrameContext& f, const SCam& cam, float x, float y, int& out_disc)
{
	const SWorldState& s = Storage();
	const int disc = DiscAt(s, x, y, cam.Px(kWorldDiscR + kWorldHitPadPx));
	out_disc = disc;
	if (disc >= 0) return s.disc_nodes[disc];
	SVec o, d;
	cam.Ray(x, y, o, d);
	int best = -1; float best_t = FLT_MAX;
	for (size_t i = 0; i < f.nodes->size(); ++i)
	{
		int item; tasg::SZone zone; float t; int face;
		if (!RowGate(*f.model, (*f.nodes)[i], item, zone)) continue;
		if (RayBox(o, d, BoxFromZone(zone), t, face) && t < best_t) { best_t = t; best = (*f.nodes)[i].node; }
	}
	const int tick = PickTick(*f.model, cam, x, y, cam.Px(kWorldTrailPickPx));
	// The nearer of a gate and the trail on the ray: a gate behind the trail does not take the click.
	if (best >= 0 && (tick < 0 || best_t <= Dot(Sub(PosOf(f.model->Sample((size_t)tick)), o), d))) return best;
	if (tick < 0) return -1;
	const int row = RowAtTick(*f.nodes, tick);
	return row >= 0 ? (*f.nodes)[row].node : -1;
}

// ---------------------------------------------------------------------------------------------
// The trail
// ---------------------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------------------
// Pieces of the drawing
// ---------------------------------------------------------------------------------------------
inline void Capsule(CWorldDrawList& out, const SCam& cam, const SSample& smp, ui::Color c)
{
	const SVec foot = PosOf(smp);
	const float r = kWorldGhostR, px = cam.Px(kWorldGhostPx);
	SVec ring_low[kWorldCircleSegments + 1], ring_high[kWorldCircleSegments + 1];
	for (int i = 0; i <= kWorldCircleSegments; ++i)
	{
		const float a = 2 * kPi * i / kWorldCircleSegments;
		ring_low[i] = V(foot.x + cosf(a) * r, foot.y + r, foot.z + sinf(a) * r);
		ring_high[i] = V(foot.x + cosf(a) * r, foot.y + kWorldGhostH - r, foot.z + sinf(a) * r);
		if (i > 0) { Band(out, true, cam, ring_low[i - 1], ring_low[i], px, c, c); Band(out, true, cam, ring_high[i - 1], ring_high[i], px, c, c); }
	}
	for (int k = 0; k < 4; ++k)
	{
		const int i = k * kWorldCircleSegments / 4;
		Band(out, true, cam, ring_low[i], ring_high[i], px, c, c);
		// The round ends: a half circle over the top and under the bottom in two planes.
		const float a = 2 * kPi * i / kWorldCircleSegments;
		SVec last_top = ring_high[i], last_bottom = ring_low[i];
		for (int j = 1; j <= kWorldCircleSegments / 4; ++j)
		{
			const float b = kPi * 0.5f * j / (kWorldCircleSegments / 4);
			const SVec top = V(foot.x + cosf(a) * r * cosf(b), foot.y + kWorldGhostH - r + r * sinf(b), foot.z + sinf(a) * r * cosf(b));
			const SVec bottom = V(foot.x + cosf(a) * r * cosf(b), foot.y + r - r * sinf(b), foot.z + sinf(a) * r * cosf(b));
			Band(out, true, cam, last_top, top, px, c, c); Band(out, true, cam, last_bottom, bottom, px, c, c);
			last_top = top; last_bottom = bottom;
		}
	}
	// The view arrow from the eye.
	const SVec eye = V(foot.x, foot.y + kWorldGhostEye, foot.z);
	const SVec dir = V(sinf(smp.yaw) * cosf(smp.pitch), -sinf(smp.pitch), cosf(smp.yaw) * cosf(smp.pitch));
	const SVec tip = Add(eye, Scale(dir, kWorldGhostArrowM));
	const SVec across = Normalize(Cross(dir, Up()));
	Band(out, true, cam, eye, tip, px * kWorldGhostArrowWidth, c, c);
	Band(out, true, cam, tip, Sub(Sub(tip, Scale(dir, kWorldArrowHeadM)), Scale(across, kWorldArrowHeadM * kWorldArrowHeadSpread)), px * kWorldGhostArrowWidth, c, c);
	Band(out, true, cam, tip, Add(Sub(tip, Scale(dir, kWorldArrowHeadM)), Scale(across, kWorldArrowHeadM * kWorldArrowHeadSpread)), px * kWorldGhostArrowWidth, c, c);
}

inline float AboveGround(IWorldQuery& query, const SSample& smp)
{
	const float lift = 0.05f;
	const float origin[3] = { smp.pos[0], smp.pos[1] + lift, smp.pos[2] }, down[3] = { 0, -1, 0 };
	float distance = 0, normal[3];
	if (query.RayLevel(origin, down, kWorldGroundProbeM, distance, normal)) return distance - lift;
	return smp.pos[1];
}

// A box of text lines (Windows-1251) at the pointer, kept inside the world.
inline void TipBox(ui::CDrawList& d, const SCam& cam, float x, float y, const std::string* lines, const ui::Color* inks, int count)
{
	using namespace ui;
	float w = 0;
	for (int i = 0; i < count; ++i) { const float t = d.TextWidth(eFontSmall, lines[i].c_str()); if (t > w) w = t; }
	const float line_h = d.LineHeight(eFontSmall), pad_x = Snap(cam.Px(kWorldTipPadX)), pad_y = Snap(cam.Px(kWorldTipPadY)), gap = Snap(cam.Px(kWorldTipGap));
	const float box_h = Snap(line_h * count + 2 * pad_y);
	// The cursor picture hangs to the bottom right of the tip, so the box drops its own height to clear it.
	SRect r = MakeRect(Snap(x + gap), Snap(y + gap) + box_h, Snap(w + 2 * pad_x), box_h);
	const SRect& world = cam.fr->world_rect;
	if (r.x1 > world.x1) { const float wd = Width(r); r.x1 = Snap(x - gap); r.x0 = r.x1 - wd; }
	if (r.y1 > world.y1) { const float ht = Height(r); r.y1 = Snap(y - gap); r.y0 = r.y1 - ht; }
	d.RoundRect(r, Snap(cam.Px(kRadiusPanel)), WithAlpha(kOnAccent, kWorldTipAlpha));
	d.RoundRectLine(r, Snap(cam.Px(kRadiusPanel)), 1, kPanelLine);
	for (int i = 0; i < count; ++i) d.Text(eFontSmall, r.x0 + pad_x, r.y0 + pad_y + line_h * i, inks[i], lines[i].c_str());
}

inline std::string HoldShort(const SItem& item)
{
	switch (item.info.opcode)
	{
	case tasg::opHoldForward: return "W";
	case tasg::opHoldMoveLeft: return "A";
	case tasg::opHoldBack: return "S";
	case tasg::opHoldMoveRight: return "D";
	case tasg::opHoldCrouch: return "C";
	case tasg::opHoldWalk: return "Wk";
	case tasg::opHoldLeanLeft: return "Q";
	case tasg::opHoldLeanRight: return "E";
	case tasg::opHoldFire: return "F";
	case tasg::opHoldZoom: return "Z";
	case tasg::opHoldAutosprint: return "Sp";
	case tasg::opHoldLeft: return "TL";
	case tasg::opHoldRight: return "TR";
	case tasg::opHoldUp: return "TU";
	case tasg::opHoldDown: return "TD";
	default: return item.info.name.substr(0, 2);
	}
}

inline const char* SideWord(int side) { return side == 1 ? "L" : side == 2 ? "R" : "auto"; }

inline SWorldBadge MakeBadge(const std::string& text, ui::EIcon icon, ui::Color color, bool released)
{
	SWorldBadge b; b.text = text; b.icon = icon; b.color = color; b.released = released;
	return b;
}

// A disc, or a pill of the disc's height when half_w is more than its radius.
inline void DiscShape(ui::CDrawList& d, float x, float y, float half_w, float r, ui::Color c)
{
	if (half_w <= r + 0.01f) { d.Circle(x, y, r, c); return; }
	d.RoundRect(ui::MakeRect(x - half_w, y - r, 2 * half_w, 2 * r), r, c);
}

inline void DiscShapeLine(ui::CDrawList& d, float x, float y, float half_w, float r, float thickness, ui::Color c)
{
	if (half_w <= r + 0.01f) { d.Ring(x, y, r, thickness, c); return; }
	const float h = thickness * 0.5f;
	d.RoundRectLine(ui::MakeRect(x - half_w - h, y - r - h, 2 * (half_w + h), 2 * (r + h)), r + h, thickness, c);
}

// Where the discs of a group stand: side by side around the middle of their samples (TRUE), or,
// for more than kWorldDiscMaxGroup rows or when one would stand farther than reach from its sample,
// one disc at the first row's sample (FALSE).
inline bool GroupLayout(const std::vector<int>& g, const std::vector<float>& anchor, float need, float reach, std::vector<float>& out)
{
	out.clear();
	const size_t n = g.size();
	if ((int)n <= kWorldDiscMaxGroup)
	{
		float cx = 0, cy = 0;
		for (size_t k = 0; k < n; ++k) { cx += anchor[g[k] * 2]; cy += anchor[g[k] * 2 + 1]; }
		cx /= n; cy /= n;
		bool fits = true;
		for (size_t k = 0; k < n; ++k)
		{
			const float x = cx + ((float)k - (n - 1) * 0.5f) * need, y = cy;
			const float dx = x - anchor[g[k] * 2], dy = y - anchor[g[k] * 2 + 1];
			if (dx * dx + dy * dy > reach * reach) fits = false;
			out.push_back(x); out.push_back(y);
		}
		if (fits) return true;
		out.clear();
	}
	out.push_back(anchor[g[0] * 2]); out.push_back(anchor[g[0] * 2 + 1]);
	return false;
}

inline bool LayoutsMeet(const std::vector<float>& a, const std::vector<float>& b, float need)
{
	for (size_t i = 0; i < a.size(); i += 2)
		for (size_t j = 0; j < b.size(); j += 2)
		{
			const float dx = a[i] - b[j], dy = a[i + 1] - b[j + 1];
			if (dx * dx + dy * dy < need * need) return true;
		}
	return false;
}

// The discs of this frame into the state (disc_nodes, disc_xy, disc_anchor, disc_count, disc_group):
// groups merge while their discs would cover each other. badge_x: where the badges of a disc start
// (right of its group), badge_line of badge_lines: its line among the group's.
inline void LayoutDiscs(SFrameContext& f, const SCam& cam, std::vector<float>& badge_x, std::vector<int>& badge_line, std::vector<int>& badge_lines)
{
	SWorldState& s = Storage();
	const IEditorModel& m = *f.model;
	const std::vector<SNodeView>& rows = *f.nodes;
	s.disc_nodes.clear(); s.disc_xy.clear(); s.disc_anchor.clear(); s.disc_count.clear(); s.disc_group_from.clear(); s.disc_group.clear();
	badge_x.clear(); badge_line.clear(); badge_lines.clear();
	std::vector<int>& row_at = s.layout_row_at; std::vector<float>& anchor = s.layout_anchor;
	row_at.clear(); anchor.clear();
	for (size_t i = 0; i < rows.size(); ++i)
	{
		SVec place;
		if (!RowPlace(m, rows[i], place)) continue;              // the row a yaw drag turns: the place noted at the press
		float x, y;
		if (!cam.Screen(place, x, y)) continue;
		row_at.push_back((int)i); anchor.push_back(x); anchor.push_back(y);
	}
	const float radius = cam.Px(kWorldDiscR), need = 2 * radius + cam.Px(kWorldDiscGap), reach = kWorldDiscReachDiameters * 2 * radius;
	std::vector<std::vector<int> >& groups = s.layout_groups;
	std::vector<std::vector<float> >& layout = s.layout_places;
	groups.resize(row_at.size()); layout.resize(row_at.size());
	for (size_t k = 0; k < row_at.size(); ++k) { groups[k].assign(1, (int)k); GroupLayout(groups[k], anchor, need, reach, layout[k]); }
	for (bool merged = true; merged; )
	{
		merged = false;
		for (size_t a = 0; a < groups.size(); ++a)
			for (size_t b = a + 1; b < groups.size(); )
			{
				if (!LayoutsMeet(layout[a], layout[b], need)) { ++b; continue; }
				groups[a].insert(groups[a].end(), groups[b].begin(), groups[b].end());
				std::sort(groups[a].begin(), groups[a].end());
				groups.erase(groups.begin() + b); layout.erase(layout.begin() + b);
				GroupLayout(groups[a], anchor, need, reach, layout[a]);
				merged = true; b = a + 1;
			}
	}
	for (size_t g = 0; g < groups.size(); ++g)
	{
		const std::vector<int>& members = groups[g];
		const bool side_by_side = GroupLayout(members, anchor, need, reach, layout[g]);
		const size_t discs = side_by_side ? members.size() : 1;
		const float right = layout[g][(discs - 1) * 2] + radius;
		for (size_t k = 0; k < discs; ++k)
		{
			s.disc_nodes.push_back(rows[row_at[members[k]]].node);
			s.disc_xy.push_back(Snap(layout[g][k * 2])); s.disc_xy.push_back(Snap(layout[g][k * 2 + 1]));
			s.disc_anchor.push_back(anchor[members[k] * 2]); s.disc_anchor.push_back(anchor[members[k] * 2 + 1]);
			s.disc_count.push_back(side_by_side ? 1 : (int)members.size());
			s.disc_group_from.push_back((int)s.disc_group.size());
			if (side_by_side) s.disc_group.push_back(rows[row_at[members[k]]].node);
			else for (size_t j = 0; j < members.size(); ++j) s.disc_group.push_back(rows[row_at[members[j]]].node);
			badge_x.push_back(right); badge_line.push_back((int)k); badge_lines.push_back((int)discs);
		}
	}
}

// What the camera frames for a disc that stands for several rows: their samples' bounds.
inline void FocusOfDisc(const SFrameContext& f, int disc, SWorldResult& out)
{
	const SWorldState& s = Storage();
	const IEditorModel& m = *f.model;
	bool any = false; SVec lo = V(0, 0, 0), hi = V(0, 0, 0);
	for (int k = 0; k < s.disc_count[disc]; ++k)
	{
		const int row = RowOfNode(*f.nodes, s.disc_group[s.disc_group_from[disc] + k]);
		if (row < 0 || (*f.nodes)[row].tick < 0 || (size_t)(*f.nodes)[row].tick >= m.SampleCount()) continue;
		const SVec p = PosOf(m.Sample((size_t)(*f.nodes)[row].tick));
		if (!any) { lo = hi = p; any = true; } else { lo = Min(lo, p); hi = Max(hi, p); }
	}
	if (!any) return;
	const SVec c = Scale(Add(lo, hi), 0.5f);
	const float r = Length(Sub(hi, lo)) * 0.5f;
	out.focus = true; out.focus_center[0] = c.x; out.focus_center[1] = c.y; out.focus_center[2] = c.z;
	out.focus_radius = r > kWorldFocusMinM ? r : kWorldFocusMinM;
}

// The tick on which a zone wait that began on tick from resolves: the first tick after from, up to
// limit (the sample the zone was made across), on which the path reaches the zone (the replayer tests the
// position of each tick, and the segment from the position of the tick before). Found by walking back
// from limit over the ticks that reach it, which are a few for a gate across the path: the cost does not
// grow with the distance from `from`. -1 when the path does not reach the zone near limit.
inline int GateReachedTick(const IEditorModel& m, const tasg::SZone& zone, int from, int limit)
{
	const size_t count = m.SampleCount();
	if (from < 0 || (size_t)from >= count) return -1;
	if (limit >= (int)count) limit = (int)count - 1;
	int first = -1, misses = 0;
	for (int t = limit; t > from; --t)
	{
		const SSample& a = m.Sample((size_t)(t - 1));
		const SSample& b = m.Sample((size_t)t);
		const tasg::SVec3 pa = { a.pos[0], a.pos[1], a.pos[2] }, pb = { b.pos[0], b.pos[1], b.pos[2] };
		if (tasg::ZoneContainsPoint(zone, pb) || tasg::ZoneSegmentIntersects(zone, pa, pb)) { first = t; misses = 0; }
		else if (first >= 0 || ++misses > 32) break;
	}
	return first;
}

}   // namespace world_detail

// ---------------------------------------------------------------------------------------------
// One insertion at a tick of the path
// ---------------------------------------------------------------------------------------------
// May an element be placed on this tick now? One answer for every way of placing (a drop, an armed
// click, T and Y), asked before the tick is clamped to the path. The samples and the nodes' ticks hold
// up to SimulatedTo() (IEditorModel): a sample at or beyond it is of an older text, whose nodes
// resolved elsewhere, or not there yet. A tick past the end of a path that still grows lies beyond the
// front too; a tick past the end of a complete path is its last sample.
bool TickIsPlaceable(const IEditorModel& m, int tick)
{
	const size_t count = m.SampleCount();
	if (!count || tick < 0) return false;
	const size_t front = m.SimulatedTo();
	SStatusView status; m.Status(status);
	const bool simulating = status.status == eStatusSimulating;
	return !((size_t)tick >= front && (front < count || simulating));
}

const char* const kPlacePendingText = "The path there is still being simulated: place it again when it is drawn in full";
const char* const kPlaceStoppedText = "The path there is not simulated: the work range ends before it. Move the end of the work range, then place it again";
const char* const kPlaceIntoJumpText = "the jump is shown as its single items now: a wait stands inside it";
const char* const kPlaceShortAirText = "Not placed: the jump's air is too short for a wait, and a wait after the jump would move everything after it";
const char* const kPlaceShortWaitText = "Not placed: the jump's wait after landing is one tick, and a wait there would move everything after it";

bool PlaceAtTickEdits(const IEditorModel& m, const SViewState& view, int element, int tick, STickPlace& out)
{
	using namespace world_detail;
	out.edits.clear(); out.after = -1; out.tick = -1; out.wait_from = -1; out.after_jump = false; out.into_jump = false; out.into_wait = false; out.pending = false; out.stopped = false; out.refused = 0; out.gate = false; out.select_node = -1; out.select_jump = false;
	memset(&out.zone, 0, sizeof(out.zone));
	const size_t count = m.SampleCount();
	if (!count || tick < 0 || element == eElRuler) return false;
	const SDocument& doc = m.Document();
	const SDocTicks dt(m);
	if (dt.nodes.empty()) return false;
	std::vector<SJump> jumps; FindJumps(doc, dt.nodes, jumps);
	// Nothing is placed where the present run's samples and nodes' ticks do not hold. The requested tick
	// is tested (TickIsPlaceable), not the sample it is clamped to.
	SStatusView status; m.Status(status);
	const bool simulating = status.status == eStatusSimulating;
	out.pending = !TickIsPlaceable(m, tick);
	out.stopped = out.pending && !simulating;
	if (out.pending) return false;
	int t = (size_t)tick < count ? tick : (int)count - 1;
	int after = -1;
	if (element == eElSplit || element == eElReference)
	{
		// No node: a split across the path, or a reference point, at the tick's sample.
		const SSample& s = m.Sample((size_t)t);
		float yaw = 0, shape[3];
		PathTangentYaw(m, (size_t)t, yaw);
		yaw = RoundDerivedAngle(yaw);
		after = dt.NodeAt(t);
		ElementGateShapeBefore(doc, after, shape);
		const float center[3] = { Round3(s.pos[0]), Round3(s.pos[1] + shape[1]), Round3(s.pos[2]) };
		ElementEditsInWorld(element, doc, after, center, yaw, view, m.AmbientStrafebot(), out.edits);
		out.after = after; out.tick = t; out.wait_from = dt.ticks[after];
		return !out.edits.empty();
	}
	const bool timer = element == eElTimerSteps || element == eElTimerMs;
	const bool gate = MakesGate(element);                        // a gate node is written (also under any element but a wait)
	const bool enters = timer || (gate && !IsJumpElement(element));   // what may stand inside a jump: a timer, or a gate (with an item on it)
	// A tick from a jump's take-off to the tick its ground() resolves on is in the jump's air (the
	// ticks before its airborne() count as its first tick in the air): a timer or a gate goes into the
	// jump, between the -jump of its airborne node and its ground(), so that it resolves there and the
	// jump's landing and everything after it keep their ticks (spec X5). Its wait begins when
	// airborne() resolves, and it must resolve kPlaceGateLeadTicks before the landing, so that ground()
	// is waited for on the landing tick. Nothing is put before a take-off (that would hold the jump
	// back). A jump, an airborne(), ground() or loading-stage wait, a tick from the landing to the end
	// of the wait after landing, and a jump too short for a wait inside it go after the jump, to the
	// tick on which its last wait resolved.
	for (size_t j = 0; j < jumps.size(); ++j)
	{
		const int from = dt.ticks[jumps[j].node], air = dt.ticks[jumps[j].node + 1], land = dt.ticks[jumps[j].node + 2], end = dt.ticks[jumps[j].node_last];
		// A jump that took off at or before the tick and whose later waits have not resolved yet: the
		// front is inside it, and where it lands is not known while the simulation runs.
		if (from >= 0 && from <= t && (air < 0 || land < 0 || end < 0) && simulating) { out.pending = true; return false; }
		if (from < 0 || air < 0 || land < 0 || end < 0 || t < from || t >= end) continue;
		if (enters && t < land && air + kPlaceGateLeadTicks <= land - kPlaceGateLeadTicks)
		{
			after = jumps[j].node + 1; out.into_jump = true;      // t < land: at least kPlaceGateLeadTicks (1) before the landing
		}
		else if (enters && t >= land && jumps[j].node_last == jumps[j].node + 3 && end - land >= kPlaceGateLeadTicks + 1)
		{
			// The jump's wait after landing: the new wait begins when ground() resolves and takes its
			// ticks from that wait, which must keep at least one (a wait costs one tick at the least).
			after = jumps[j].node + 2; out.into_wait = true;
			if (t < land + kPlaceGateLeadTicks) t = land + kPlaceGateLeadTicks;
		}
		else
		{
			// A wait that cannot go into the jump goes after it, to the tick on which its last wait
			// resolved, and costs a tick at the least: unless a timer right after the jump gives up that
			// tick, everything after it would move. Where it was put on the jump's air or on its wait
			// after landing (a jump too short for a wait in its air, a wait after landing of one tick),
			// nothing is placed and the toast says why (the ruling of Task 18 of plan 2).
			const bool short_air = enters && t < land;
			const bool short_wait = enters && t >= land && jumps[j].node_last == jumps[j].node + 3;
			if ((short_air || short_wait) && !TimerAfter(doc, dt, jumps[j].node_last, end + kPlaceGateLeadTicks))
			{
				out.refused = short_air ? kPlaceShortAirText : kPlaceShortWaitText;
				return false;
			}
			t = end; after = jumps[j].node_last; out.after_jump = true;
		}
		break;          // a jump that takes off on that tick (a chain) is not entered
	}
	// Else the last node whose wait resolved at or before the tick: a tick on which a node resolves
	// (a gate's own tick) puts the element after that node.
	if (after < 0) after = dt.NodeAt(t);
	int from = dt.ticks[after] >= 0 ? dt.ticks[after] : 0;      // the tick on which the new wait begins
	int g = t;                                                   // a gate: the sample it stands at
	if (gate && g < from + kPlaceGateLeadTicks) g = from + kPlaceGateLeadTicks;
	// A gate's wait must begin before the actor reaches it: it stands kPlaceGateLeadTicks after the tick
	// its wait begins on at the earliest. And the wait of a gate that follows must still begin before
	// the actor reaches that gate: when the new wait would resolve too late for it, the element goes
	// after that gate (and so on). Inside a jump the node that follows is its ground().
	for (int guard = 0; guard < (int)dt.nodes.size() && !out.into_jump && !out.into_wait; ++guard)
	{
		if (gate && g < from + kPlaceGateLeadTicks) g = from + kPlaceGateLeadTicks;
		const int resolves = gate ? g : (timer ? (t > from ? t : from + 1) : from);
		const int next = ElementInsertedAfter(doc, after) + 1;
		if (next >= (int)dt.nodes.size()) break;
		const int w = dt.nodes[next].wait_item;
		if (w < 0 || doc.items[w].info.opcode != tasg::opWaitZone || dt.ticks[next] < 0 || dt.ticks[next] >= resolves + kPlaceGateLeadTicks) break;
		after = next; from = dt.ticks[next];
		if (t < from) t = from;
	}
	if ((size_t)g >= count) g = (int)count - 1;
	out.after = after; out.wait_from = from;
	const int ambient = m.AmbientStrafebot();
	// A waitPH counts physics steps (TickSteps): every count written into one or given up by one is ticks
	// times the steps of a tick (E-I5). A rest of any count keeps the ticks of everything after it: the
	// replayer waits ceil(n / steps) ticks, and ceil((n - c * steps) / steps) = ceil(n / steps) - c for a
	// whole c, so a split never needs the rest to be a whole number of ticks (fix round 1 of Task 20).
	const int steps = TickSteps(m);
	if (timer)
	{
		// The timer counts from the tick its wait begins on (X5); a following timer of the same kind keeps its tick.
		int n = t - from;
		if (n < 1) n = 1;
		const float tick_ms = TickMs(m);
		char text[48];
		if (element == eElTimerSteps) snprintf(text, sizeof(text), "waitPH(%d)", n * steps);
		else snprintf(text, sizeof(text), "waitMS(%d)", (int)floorf(n * tick_ms + 0.5f));
		const int op_after = out.into_jump ? 0 : TimerAfter(doc, dt, after, from + n);
		SEdit timer_edit = MakeEdit(eEditInsertNode, after, out.into_jump ? 1 : 0, 1, 0.f, text, ambient);
		if (out.into_wait) { timer_edit.b = 2; GiveUpTicks(timer_edit, tasg::opWaitPH, n, tick_ms, steps); }     // a jump's wait after landing is a waitPH
		else if (op_after && op_after != (element == eElTimerSteps ? tasg::opWaitPH : tasg::opWaitMS))
			GiveUpTicks(timer_edit, op_after, n, tick_ms, steps);     // the other kind of timer after it: ticks given up (c = 2, 3)
		out.edits.push_back(timer_edit);
		out.tick = from + n;
	}
	else
	{
		// Across the path at the gate's sample, with the shape of the gate before it (see ElementEditsInWorld).
		const SSample& s = m.Sample((size_t)g);
		float yaw = 0, shape[3];
		PathTangentYaw(m, (size_t)g, yaw);
		yaw = RoundDerivedAngle(yaw);
		ElementGateShapeBefore(doc, after, shape);
		const float center[3] = { Round3(s.pos[0]), Round3(s.pos[1] + shape[1]), Round3(s.pos[2]) };
		out.zone = ElementGateZone(center, shape, -yaw, 0.f);
		if (out.into_jump || out.into_wait)
		{
			// The gate node into the jump's air or its wait after landing (node after + 1 then), and an
			// element that is no gate on it.
			int cost = g - from;                      // the ticks the gate's wait takes from the wait after landing
			if (out.into_wait)
			{
				// It resolves when the actor first reaches the zone (a gate has depth), which may be a
				// few ticks before its sample: the wait after it must start from that tick.
				const int reached = world_detail::GateReachedTick(m, out.zone, from, g);
				if (reached > from) cost = reached - from;
				g = from + cost;
				SEdit gate_edit = MakeEdit(eEditInsertNode, after, 2, 2, (float)cost, tasg::FormatZoneText(out.zone), ambient);
				GiveUpTicks(gate_edit, tasg::opWaitPH, cost, TickMs(m), steps);
				out.edits.push_back(gate_edit);
			}
			else out.edits.push_back(MakeEdit(eEditInsertNode, after, 1, 0, 0.f, tasg::FormatZoneText(out.zone), ambient));
			if (element != eElGate)
			{
				SDocument scratch = doc;
				std::vector<SEdit> more;
				if (ApplyEdit(scratch, out.edits[0])) ElementEditsOnNode(element, scratch, after + 1, view, ambient, more);
				out.edits.insert(out.edits.end(), more.begin(), more.end());
			}
		}
		else
		{
			ElementEditsInWorld(element, doc, after, center, yaw, view, ambient, out.edits);
			// A timer wait that follows the gate gives up the ticks the gate costs and keeps its tick.
			const int reached = world_detail::GateReachedTick(m, out.zone, from, g);
			const int r = reached > from ? reached : g;
			// Only an element that writes a gate gives that cost: a trigger wait (ground(), airborne(),
			// a loading stage) writes no zone, and the ticks the actor needs to reach a zone that is never
			// written are none of its.
			const int op_after = gate && !out.edits.empty() && out.edits[0].kind == eEditInsertNode && out.edits[0].b == 0 && out.edits[0].c == 0 ? TimerAfter(doc, dt, after, r) : 0;
			if (op_after) GiveUpTicks(out.edits[0], op_after, r - from, TickMs(m), steps);
		}
		out.gate = gate;
		out.tick = gate ? g : from;
	}
	out.select_node = out.into_jump || out.into_wait ? after + 1 : ElementInsertedAfter(doc, after) + 1;
	out.select_jump = IsJumpElement(element);
	return !out.edits.empty();
}

// Taking a gate out of the route (delete, or a move to another place) gives its ticks back: the
// timer wait that follows it (waitPH, or waitMS in milliseconds) began when the gate resolved, and
// begins on the tick of the node before once the gate is gone, so it gets the ticks the gate cost
// (the ticks between that node and the gate) and what follows keeps its tick. That is the inverse of
// the split a placing makes (eEditInsertNode with c = 2, 3). Only a gate (a zone wait) outside a jump
// gives ticks back: a timer that is removed was a decision about time. The edits come first in the
// list of the removal, before an item is gone and the items' numbers move.
// A gift needs the ticks of the gate and of the node before it, and both must be ticks the present run
// vouches for: the placing's own test (TickIsPlaceable) for each. While a text waits or a run has not
// passed them (a re-simulation a placing started, a text whose run has not begun, whose ticks are still
// the text's before; or a work range that ends before them), the removal would keep the route's ticks
// unknown: FALSE then, nothing is added, and the caller refuses the removal with kPlacePendingText
// (kPlaceStoppedText when nothing simulates, *out_stopped). On a complete path a gate that never
// resolved (its tick, or the one before, reads -1) costs nothing and is removed as it is; a path cut at
// the end of the work range (horizon "limit" at or beyond the work range's end) is not complete: a gate
// there was not simulated, and its removal is refused too (Task 18 of plan 2, fix round 1). The horizon
// "limit" of the 30 minutes of script time before that end is a complete path (fix round 2), as the
// session's own test in FinishRun reads it.
bool CostGivenBackEdits(const IEditorModel& m, const std::vector<int>& removed, std::vector<SEdit>& out, bool* out_stopped)
{
	using namespace world_detail;
	if (out_stopped) *out_stopped = false;
	SStatusView status; m.Status(status);
	const bool simulating = status.status == eStatusSimulating;
	const bool cut = !simulating && status.horizon == eHorizonLimit && m.WorkEnd() != UINT_MAX && status.tick >= m.WorkEnd();
	const bool complete = !simulating && !cut && m.SimulatedTo() >= m.SampleCount();
	const SDocument& doc = m.Document();
	const SDocTicks dt(m);
	const int count = (int)dt.nodes.size();
	std::vector<SJump> jumps; FindJumps(doc, dt.nodes, jumps);
	std::vector<char> gone(count, 0);
	for (size_t i = 0; i < removed.size(); ++i) if (removed[i] > 0 && removed[i] < count) gone[removed[i]] = 1;
	std::vector<int> gift(count, 0);
	for (int k = 1; k < count; ++k)
	{
		if (!gone[k]) continue;
		const int w = dt.nodes[k].wait_item;
		if (w < 0 || doc.items[w].info.opcode != tasg::opWaitZone) continue;
		bool in_jump = false;
		for (size_t j = 0; j < jumps.size(); ++j) if (k >= jumps[j].node && k <= jumps[j].node_last) in_jump = true;
		if (in_jump) continue;
		int next = k + 1;
		while (next < count && gone[next]) ++next;
		if (next >= count) continue;
		const int nw = dt.nodes[next].wait_item;
		const int op = nw >= 0 ? doc.items[nw].info.opcode : 0;
		if (op != tasg::opWaitPH && op != tasg::opWaitMS) continue;
		const int tg = dt.ticks[k], tb = dt.ticks[k - 1];
		if (!TickIsPlaceable(m, tg) || !TickIsPlaceable(m, tb))
		{
			if (complete && (tg < 0 || tb < 0)) continue;
			if (out_stopped) *out_stopped = !simulating;
			return false;
		}
		if (tg > tb) gift[next] += tg - tb;
	}
	const float tick_ms = TickMs(m);
	const int steps = TickSteps(m);
	for (int n = 1; n < count; ++n)
	{
		if (!gift[n]) continue;
		const SItem& it = doc.items[dt.nodes[n].wait_item];
		const float add = it.info.opcode == tasg::opWaitMS ? (float)gift[n] * tick_ms : (float)(gift[n] * steps);     // a waitPH in steps (E-I5)
		out.push_back(MakeEdit(eEditSetValue, dt.nodes[n].wait_item, 0, 0, it.info.value + add));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------------------------
void ResetWorldState()
{
	SWorldState& s = world_detail::Storage();
	s.drag = eWorldDragNone; s.press_x = s.press_y = 0; s.moved = false; s.group_open = false; s.press_shift = false;
	memset(&s.press_frame, 0, sizeof(s.press_frame));
	s.drag_item = -1; s.drag_row = -1; s.drag_face = -1;
	memset(&s.zone_start, 0, sizeof(s.zone_start));
	s.value_start = s.angle_start = s.param_start = 0; s.grab_offset = world_detail::V(0, 0, 0);
	s.drag_center = world_detail::V(0, 0, 0); s.drag_center_known = false; s.drag_trail.clear(); s.drag_samples.clear(); s.drag_samples_from = 0;
	s.bubble_jump_m = 0; s.bubble_landing = -1; s.bubble_last = -1; s.bubble_jump = false;
	s.placed_node = -1; s.placed_time = -1000;
	s.last_playhead = 0; s.ring_ticks.clear(); s.ring_started.clear();
	memset(&s.handles, 0, sizeof(s.handles));
	s.gizmo_base_node = -1; s.gizmo_base[0] = s.gizmo_base[1] = 0;
	s.handles.gate_item = -1; s.handles.dial_item = -1;
	s.disc_nodes.clear(); s.disc_xy.clear(); s.disc_anchor.clear(); s.disc_count.clear(); s.disc_group_from.clear(); s.disc_group.clear(); s.trail_xy.clear(); s.trail_runs.clear(); s.trail_vertices = 0; s.trail_dots = 0;
	for (int k = 0; k < 2; ++k)
	{
		SWorldPathIndex& ix = s.path_index[k];
		ix.built = false; ix.revision = 0; ix.count = 0; ix.runs = 0; ix.first_notice = -1; ix.first = ix.last = world_detail::V(0, 0, 0); ix.arc.clear(); ix.walls.clear(); ix.bots.clear(); ix.chunk_lo.clear(); ix.chunk_hi.clear(); ix.chunk_len.clear(); ix.marks.clear();
		s.trail_points[k].clear();
	}
	s.trail_stride.clear(); s.trail_kept.clear(); s.trail_run_starts.clear();
	s.changer_contact_tick = -1; s.changer_contact_live = false; s.changer_contact_at_start = false; s.changer_contact_at = -1; s.changer_contact_shape = -1;
	s.facts_revision = 0; s.facts_valid = false; s.facts.clear(); s.facts_path_revision = 0;
	s.jump_pills.clear(); s.jump_shown.clear(); s.jump_shown_xy.clear(); s.label_taken.clear();
	s.changers.clear(); s.changers_built = false; s.changers_count = 0; s.changers_revision = 0;
	world_detail::PreviewCache().valid = false;
	s.layout_valid = false; memset(s.layout_key, 0, sizeof(s.layout_key)); s.badge_x.clear(); s.badge_line.clear(); s.badge_lines.clear();
	s.badge_push_node = -1; s.badge_push_dx = 0;
	s.flow_phase = 0; s.flow_time = -1;
	s.ghost_tick = -1; s.ghost_playhead_tick = -1; s.compare_ghost_tick = -1;
	s.notice_marks.clear(); s.notice_pill.clear(); s.notice_tip.clear(); s.notices_built = false; s.notices_revision = 0; s.notices_unvouched = UINT_MAX;
	s.notice_drawn.clear(); s.notice_xy.clear(); s.notice_taken.clear();
	s.horizon_reason.clear(); s.horizon_pill.clear(); s.horizon_key_tick = -1; s.horizon_key_kind = -1; s.horizon_key_reason.clear();
	s.horizon_drawn_tick = -1; s.tail_drawn_tick = -1; s.horizon_xy[0] = s.horizon_xy[1] = s.tail_xy[0] = s.tail_xy[1] = 0;
	s.throws.clear(); s.throw_drawn.clear(); s.throw_pill_of.clear(); s.throw_end_xy.clear(); s.throw_pills.clear();
	s.fuse_throw = -1; s.fuse_xy[0] = s.fuse_xy[1] = 0; s.fuse_text.clear(); s.fuse_left_ms = -1;
	world_detail::Ready() = true;
}

SWorldState& WorldState()
{
	if (!world_detail::Ready()) ResetWorldState();
	return world_detail::Storage();
}

void NodeBadges(const IEditorModel& model, const SNodeView& row, std::vector<SWorldBadge>& out)
{
	using namespace world_detail;
	using namespace ui;
	std::vector<SWorldBadge> all;
	if (row.is_jump)
	{
		all.push_back(MakeBadge("", eIconJump, kCatMacro, false));
		if (row.strafed) all.push_back(MakeBadge(row.jump_side < 0 ? "bot" : SideWord(row.jump_side), eIconCount, kWorldBot, false));
		// A strafed jump on which the bot did not steer (spec X6): no tick of its air carries the bot's
		// flag. The bot steers only with a movement key held on the jump tick and at a tick of one step:
		// the badge names the reason that holds (the movement keys of the take-off sample's mstate_wishful,
		// mcFwd | mcBack | mcLStrafe | mcRStrafe of actor_defs.h), and none when neither does.
		const unsigned kMoveKeys = 15u;
		const size_t simulated = model.SimulatedTo();
		if (row.strafed && row.reached && row.tick >= 0 && row.tick_landing > row.tick && (size_t)row.tick_landing < simulated)
		{
			bool steered = false;
			for (int t = row.tick; t <= row.tick_landing && !steered; ++t) steered = (model.Sample((size_t)t).flags & kSampleFlagBotSteers) != 0;
			if (!steered)
			{
				SInfoView info; model.Info(info);
				char text[48];
				if (info.lockstep != 1) snprintf(text, sizeof(text), "bot idle: tick x%d", info.lockstep);
				else if ((model.Sample((size_t)row.tick).mstate_wishful & kMoveKeys) == 0) snprintf(text, sizeof(text), "bot idle: no key");
				else snprintf(text, sizeof(text), "bot idle");
				all.push_back(MakeBadge(text, eIconCount, kWarning, false));
			}
		}
	}
	std::vector<int> items;
	ViewItems(model, row, items);
	const SDocument& doc = model.Document();
	for (size_t i = 0; i < items.size(); ++i)
	{
		const SItem& it = doc.items[items[i]];
		if (it.kind == eItemHold)
		{
			if (it.info.opcode == tasg::opHoldJump) all.push_back(MakeBadge("", eIconJump, kCatMacro, !it.info.hold_on));
			else all.push_back(MakeBadge(HoldShort(it), eIconCount, kCatKeys, !it.info.hold_on));
		}
		else if (it.kind == eItemFunction && it.info.opcode == tasg::opYawAbsolute) all.push_back(MakeBadge("", eIconLook, kCatLook, false));
		else if (it.kind == eItemPulse && it.info.opcode == tasg::opTriggerJump) all.push_back(MakeBadge("", eIconJump, kCatMacro, false));
		else if (it.kind == eItemConsole)
		{
			int which = 0, value = 0;
			if (!StrafebotToken(it, which, value) || value < 0) continue;
			if (which == 1) all.push_back(MakeBadge(SideWord(value), eIconCount, kWorldBot, false));
			else all.push_back(MakeBadge("bot", eIconCount, kWorldBot, value == 0));
		}
	}
	out.clear();
	if ((int)all.size() <= kWorldBadgeMax) { out = all; return; }
	out.assign(all.begin(), all.begin() + (kWorldBadgeMax - 1));
	char more[16];
	snprintf(more, sizeof(more), "+%d", (int)all.size() - (kWorldBadgeMax - 1));
	out.push_back(MakeBadge(more, eIconCount, kTextDim, false));
}

// ---------------------------------------------------------------------------------------------
// The frame
// ---------------------------------------------------------------------------------------------
void BuildWorld(SFrameContext& f, const SWorldFrame& frame, IWorldQuery& query, const SDragPayload& drag, CWorldDrawList& out_3d, SWorldResult& out)
{
	using namespace world_detail;
	using namespace ui;
	SWorldState& s = WorldState();
	out.clicked_node = -1; out.clicked_empty = false; out.hover_tick = -1; out.dragging = false;
	out.focus = false; out.focus_center[0] = out.focus_center[1] = out.focus_center[2] = 0; out.focus_radius = 0;
	if (!f.c || !f.model || !f.view || !f.nodes) return;
	const SInput& in = f.c->Input();
	const SCam cam(frame, f.c->Scale());
	IEditorModel& m = *f.model;
	const float mx = in.mouse_x, my = in.mouse_y;
	const bool inside = in.mouse_valid && Contains(frame.world_rect, mx, my);
	const bool free = inside && !f.c->MouseTaken();
	// A palette tile being dragged is the active widget for the whole drag, so MouseTaken() is TRUE
	// throughout: the payload lands in the world wherever no panel is under the pointer.
	const bool drop_free = inside && !f.c->PointerOverPanel();
	// The paths' index (once per revision) and this frame's projected samples, for picking and drawing.
	PrepareTrail(m, cam, true);
	const unsigned document_at_start = m.DocumentRevision(), path_at_start = m.PathRevision();
	// The ruler lives while its tile is armed: Esc or arming something else clears it.
	if (f.view->armed_element != eElRuler) { f.view->ruler_on = false; f.view->ruler_points = 0; }
	// The flow of play: the phase adds the speed at the playhead times this frame's time.
	{
		const double dt = s.flow_time >= 0 && in.time > s.flow_time ? in.time - s.flow_time : 0.0;
		if (m.Playing() && m.SampleCount())
		{
			const size_t ph = m.Playhead() < m.SampleCount() ? m.Playhead() : m.SampleCount() - 1;
			s.flow_phase += (float)(Horizontal(m.Sample(ph).vel) * (dt < kWorldFlowMaxStepSeconds ? dt : kWorldFlowMaxStepSeconds));
			if (s.flow_phase > kWorldFlowDashM * 2000.f) s.flow_phase -= kWorldFlowDashM * 2000.f;     // a whole number of periods: keeps float precision
		}
		s.flow_time = in.time;
	}

	// --- Input -------------------------------------------------------------------------------
	if (drag.active)
	{
		if (in.released[0] && drop_free)
		{
			SPlace p; PlanPlace(f, cam, query, drag.element_id, mx, my, p);
			Place(f, p);
		}
	}
	else if (s.drag != eWorldDragNone)
	{
		if (fabsf(mx - s.press_x) + fabsf(my - s.press_y) > cam.Px(kWorldClickSlop)) s.moved = true;
		if (s.drag != eWorldDragClick && s.moved && (in.down[0] || in.released[0])) GizmoDrag(f, s.press_frame, query);     // with the camera of the press
		if (!in.down[0] || in.released[0])
		{
			// A press that did not move is a click, also on a handle (a disc can lie over a gate's foot).
			if (!s.moved && s.drag != eWorldDragAlt)
			{
				if (f.view->armed_element == eElRuler)
				{
					// The ruler: the first click sets a, the second b, a third starts again. It stays armed.
					SVec p;
					if (RulerPoint(f, cam, query, mx, my, p))
					{
						SViewState& v = *f.view;
						if (v.ruler_points != 1) { v.ruler_a[0] = p.x; v.ruler_a[1] = p.y; v.ruler_a[2] = p.z; v.ruler_points = 1; }
						else { v.ruler_b[0] = p.x; v.ruler_b[1] = p.y; v.ruler_b[2] = p.z; v.ruler_points = 2; }
						v.ruler_on = true;
					}
				}
				else if (f.view->armed_element >= 0)
				{
					const int element = f.view->armed_element;
					SPlace p; PlanPlace(f, cam, query, element, mx, my, p);
					Place(f, p);
					if (!(f.view->armed_sticky || in.shift || s.press_shift)) f.view->armed_element = -1;
				}
				else
				{
					int disc = -1;
					const int node = Pick(f, cam, mx, my, disc);
					if (disc >= 0 && s.disc_count[disc] > 1) FocusOfDisc(f, disc, out);     // the rows of a group come apart
					const bool add = in.shift || s.press_shift;
					if (node < 0) { if (!add) f.view->selected_nodes.clear(); out.clicked_empty = true; }
					else
					{
						out.clicked_node = node;
						if (!add) f.view->selected_nodes.assign(1, node);
						else if (!IsSelected(f, node)) f.view->selected_nodes.push_back(node);
					}
				}
			}
			CloseGroup(f);
			s.drag = eWorldDragNone;
		}
	}
	else if (in.pressed[0] && free)
	{
		s.press_x = mx; s.press_y = my; s.moved = false; s.press_shift = in.shift; s.press_frame = frame;
		// Handles are drawn over the discs and win where they are drawn; the move handle stands clear of every disc.
		if (!GizmoPress(f, frame, mx, my)) s.drag = eWorldDragClick;
	}
	// Alt and the wheel: the selected row's timer by one tick per notch.
	if (free && in.alt && in.wheel != 0 && s.drag == eWorldDragNone && !m.Document().read_only)
	{
		const int row = SelectedRow(f);
		std::vector<SNode> nodes; BuildNodes(m.Document(), nodes);
		if (row >= 0 && !(*f.nodes)[row].is_jump && (*f.nodes)[row].node > 0 && (*f.nodes)[row].node < (int)nodes.size())
		{
			const int w = nodes[(*f.nodes)[row].node].wait_item;
			const SItem* it = w >= 0 ? &m.Document().items[w] : 0;
			if (it && (it->info.opcode == tasg::opWaitPH || it->info.opcode == tasg::opWaitMS))
			{
				SInfoView info; m.Info(info);
				const float notches = in.wheel > 0 ? floorf(in.wheel + 0.5f) : -floorf(-in.wheel + 0.5f);
				const float tick = it->info.opcode == tasg::opWaitPH ? (float)TickSteps(m) : floorf(info.tick_seconds * 1000.f + 0.5f);     // a waitPH counts steps (E-I5)
				float value = it->info.value + notches * tick;
				if (value < tick) value = tick;
				if (value != it->info.value)
				{
					m.BeginEditGroup();
					ApplyOne(f, MakeEdit(eEditSetValue, w, 0, 0, value, std::string(), m.AmbientStrafebot()));
					m.EndEditGroup();
				}
				f.c->Toolkit().wheel_used = true;
			}
		}
	}
	// The rows and the trail again when an edit of this frame changed the document or the path.
	if (m.DocumentRevision() != document_at_start || m.PathRevision() != path_at_start) BuildNodeViews(m, *f.nodes);
	PrepareTrail(m, cam, false);
	out.dragging = s.drag != eWorldDragNone && s.drag != eWorldDragClick;

	// --- Drawing ------------------------------------------------------------------------------
	CDrawList& d = f.c->Draw();
	CDrawList& over = f.c->Overlay();
	d.PushClip(frame.world_rect);
	over.PushClip(frame.world_rect);
	const double now = in.time;
	const size_t count = m.SampleCount();
	SStatusView status; m.Status(status);
	SInfoView info; m.Info(info);
	const std::vector<SNodeView>& rows = *f.nodes;
	const int selected_row = SelectedRow(f);

	// Trail: the predicted path, and the live run where it differs.
	{
		const size_t trail_before = out_3d.VertexCount();
		size_t pale_from = SIZE_MAX, pale_to = SIZE_MAX;
		if (selected_row >= 0 && rows[selected_row].reached && rows[selected_row].tick >= 0)
		{
			pale_from = (size_t)rows[selected_row].tick; pale_to = count;
			for (size_t i = (size_t)selected_row + 1; i < rows.size(); ++i)
				if (rows[i].reached && rows[i].tick > rows[selected_row].tick) { pale_to = (size_t)rows[i].tick; break; }
			if (rows[selected_row].is_jump && rows[selected_row].tick_end > rows[selected_row].tick) pale_to = (size_t)rows[selected_row].tick_end;
		}
		STrailPart predicted, live; bool differs;
		const int finish_tick = m.FinishTick();
		TrailParts(m, status, predicted, live, differs, !info.tail_covered && finish_tick >= 0 ? (size_t)finish_tick : SIZE_MAX);
		s.trail_xy.clear(); s.trail_runs.clear(); s.trail_dots = 0;
		Trail(f, cam, out_3d, predicted, pale_from, pale_to);
		if (differs) Trail(f, cam, out_3d, live, SIZE_MAX, SIZE_MAX);
		s.trail_vertices = out_3d.VertexCount() - trail_before;
	}

	// Gates (and the start zone).
	const unsigned playhead = m.Playhead();
	for (size_t i = 0; i < rows.size(); ++i)
	{
		int item; tasg::SZone zone;
		if (!RowGate(m, rows[i], item, zone)) continue;
		const bool sel = IsSelected(f, rows[i].node);
		Color c = kAccent;
		// A gate the run has not reached is missed only when nothing simulates: while the session
		// simulates (also in the frame after an edit, whose path is cut at the changed tick) its tick
		// is not known yet, and it is waiting.
		if (item < 0) c = kStart;
		else if (!rows[i].reached) c = status.status == eStatusSimulating ? WithAlpha(kAccent, kWorldGateWaitAlpha) : kError;
		else if ((unsigned)rows[i].tick > playhead) c = WithAlpha(kAccent, kWorldGateWaitAlpha);
		const SBox box = BoxFromZone(zone);
		BoxFaces(out_3d, cam, box, WithAlpha(c, sel ? kWorldGateFaceSel : kWorldGateFace));
		BoxEdges(out_3d, cam, box, cam.Px(sel ? kWorldGateEdgeSelPx : kWorldGateEdgePx), sel && item >= 0 ? kAccentHot : c, kWorldGateSeeThrough);
		if (rows[i].reached && rows[i].tick >= 0 && (size_t)rows[i].tick < count)
		{
			const SSample& smp = m.Sample((size_t)rows[i].tick);
			const SVec dir = Normalize(V(smp.vel[0], 0, smp.vel[2]));
			if (Length(dir) > 0)
			{
				const SVec tail = Sub(box.center, Scale(dir, kWorldArrowM * 0.5f)), tip = Add(box.center, Scale(dir, kWorldArrowM * 0.5f));
				const SVec across = Cross(dir, Up());
				const float px = cam.Px(kWorldArrowPx);
				Band2(out_3d, cam, tail, tip, px, c, kWorldGateSeeThrough);
				Band2(out_3d, cam, tip, Add(Sub(tip, Scale(dir, kWorldArrowHeadM)), Scale(across, kWorldArrowHeadM * kWorldArrowHeadSpread)), px, c, kWorldGateSeeThrough);
				Band2(out_3d, cam, tip, Sub(Sub(tip, Scale(dir, kWorldArrowHeadM)), Scale(across, kWorldArrowHeadM * kWorldArrowHeadSpread)), px, c, kWorldGateSeeThrough);
			}
		}
	}

	// Level changers with their destination and the time of the contact (X14). Read once per changer
	// set: the steady frame (and a frame of a growing live run) neither copies the changers nor builds
	// their texts. The time is the statistics' (the tile "Level changer", ChangerContact; Task 20 of
	// plan 2), above the changer the contact is at. Every shape of a changer is drawn as the game tests it
	// (a turned box, a sphere); the label stands above one shape: the one nearest the contact while the
	// contact is at this changer, else the changer's largest (the middle of all its shapes can be empty space).
	const size_t changer_n = m.LevelChangerCount();
	const bool views_new = !s.changers_built || s.changers_count != changer_n || s.changers_revision != m.PathRevision();
	if (views_new)
	{
		s.changers.resize(changer_n);
		for (size_t i = 0; i < changer_n; ++i)
		{
			SLevelChangerView lc; m.LevelChanger(i, lc);
			SWorldChangerView& v = s.changers[i];
			v.shapes.resize(lc.shapes.size()); v.largest = -1;
			float largest = -1;
			for (size_t k = 0; k < lc.shapes.size(); ++k)
			{
				v.shapes[k] = ChangerShape(lc.shapes[k]);
				const float volume = ChangerShapeVolume(v.shapes[k]);
				if (volume > largest) { largest = volume; v.largest = (int)k; }
			}
			v.to = Cp("to " + lc.destination); v.enter = -1; v.live = false; v.at_start = false; v.finish_built = false;
		}
		s.changers_built = true; s.changers_count = changer_n; s.changers_revision = m.PathRevision();
	}
	ChangerContactOfFrame(m, status, views_new);
	for (size_t i = 0; i < changer_n; ++i)
	{
		SWorldChangerView& view = s.changers[i];
		for (size_t k = 0; k < view.shapes.size(); ++k)
		{
			const SWorldChangerShape& sh = view.shapes[k];
			if (sh.sphere)
			{
				SphereFaces(out_3d, cam, sh.box.center, sh.radius, WithAlpha(kWorldChanger, kWorldChangerFace));
				SphereEdges(out_3d, cam, sh.box.center, sh.radius, cam.Px(kWorldGateEdgePx), kWorldChanger, kWorldGateSeeThrough);
			}
			else
			{
				BoxFaces(out_3d, cam, sh.box, WithAlpha(kWorldChanger, kWorldChangerFace));
				BoxEdges(out_3d, cam, sh.box, cam.Px(kWorldGateEdgePx), kWorldChanger, kWorldGateSeeThrough);
			}
		}
		// The label stands above one shape as it is seen (ChangerLabelAnchor), never across it.
		const int label_shape = s.changer_contact_at == (int)i && s.changer_contact_shape >= 0 ? s.changer_contact_shape : view.largest;
		if (label_shape < 0 || (size_t)label_shape >= view.shapes.size()) continue;
		float lx, ly;
		if (!ChangerLabelAnchor(cam, view.shapes[(size_t)label_shape], lx, ly)) continue;
		const float line_h = d.LineHeight(eFontSmall), gap = Snap(cam.Px(kWorldLabelGap));
		const std::string& to = view.to;
		d.Text(eFontSmall, Snap(lx - d.TextWidth(eFontSmall, to.c_str()) * 0.5f), Snap(ly - gap - line_h), kWorldChangerText, to.c_str());
		const int enter = s.changer_contact_at == (int)i ? s.changer_contact_tick : -1;
		const bool live = s.changer_contact_live, at_start = s.changer_contact_at_start;
		if (enter >= 0)
		{
			if (!view.finish_built || view.enter != enter || view.live != live || view.at_start != at_start)
			{
				// The tile's words: "about" while predicted, the live run's time without it, "at the start"
				// for a contact on tick 1 or before; "finish" is the program's end (Time to end), not this.
				char text[64];
				if (at_start) snprintf(text, sizeof(text), "reached at the start");
				else snprintf(text, sizeof(text), live ? "reached %.2f s" : "reached about %.2f s", enter * info.tick_seconds);
				view.finish = text; view.enter = enter; view.live = live; view.at_start = at_start; view.finish_built = true;
			}
			d.Text(eFontSmall, Snap(lx - d.TextWidth(eFontSmall, view.finish.c_str()) * 0.5f), Snap(ly - gap - line_h * 2), kTextDim, view.finish.c_str());
		}
	}

	// Notices, the horizon and the end of the covered path (spec W6, 12, R13; plan 3 Task 24). A notice
	// mark is an amber dot on the trail at its tick with a pill of its words above (a point notice a
	// smaller dot without words); the mark at the first unvouched tick says the whole reason. The pointer
	// over a mark shows the whole reason (below, before the trail's ghost). The horizon stands as a pill
	// with its reason at the path's last tick. Texts are made once per path revision or status change.
	{
		if (!s.notices_built || s.notices_revision != m.PathRevision() || s.notices_unvouched != status.unvouched_from)
		{
			s.notice_marks = s.path_index[0].marks;          // made by the index's one pass over the path (PrepareTrail)
			s.notice_pill.resize(s.notice_marks.size()); s.notice_tip.resize(s.notice_marks.size());
			for (size_t k = 0; k < s.notice_marks.size(); ++k)
			{
				const SNoticeMark& mk = s.notice_marks[k];
				// A change-level verdict joins the reason in its own words; a rejected one also says where the warp
				// landed (the actor of the mark's own sample).
				const bool verdict = (mk.bits & (kNoticeLevelChangeApproved | kNoticeLevelChangeRejected)) != 0;
				const size_t warp_at = (size_t)mk.tick < count ? (size_t)mk.tick : count - 1;
				const SVec warp = verdict ? PosOf(m.Sample(warp_at)) : V(0.f, 0.f, 0.f);
				const float warp_pos[3] = { warp.x, warp.y, warp.z };
				// The moved bit names its object (design 2026-11-27-tas-physics-prediction, 6.3).
				const std::string moved = (mk.bits & kNoticesNamed) ? m.MovedObjectName(mk.tick) : std::string();
				const std::string reason = NoticeReasonItem(mk.bits, mk.tick, verdict ? warp_pos : 0, mk.item, moved.empty() ? 0 : moved.c_str());
				s.notice_tip[k] = Cp(reason);
				unsigned first = 0;
				while (first + 1 < kNoticeBits && !((mk.bits & kNoticesUnvouching ? mk.bits & kNoticesUnvouching : mk.bits) & (1u << first))) ++first;
				s.notice_pill[k] = mk.tick == status.unvouched_from || verdict || (mk.unvouching && ((1u << first) == kNoticeItemNotRun || (1u << first) == kNoticeNotPredicted)) ? Cp(reason) : mk.unvouching ? Cp(NoticeName(first)) : std::string();
			}
			s.notices_built = true; s.notices_revision = m.PathRevision(); s.notices_unvouched = status.unvouched_from;
		}
		s.notice_drawn.clear(); s.notice_xy.clear();
		const float dot = cam.Px(kWorldNoticeDotR), point_dot = cam.Px(kWorldNoticePointDotR), lift = Snap(cam.Px(kWorldNoticeLift));
		std::vector<SRect>& taken = s.notice_taken;
		taken.clear();
		for (size_t k = 0; k < s.notice_marks.size(); ++k)
		{
			const SNoticeMark& mk = s.notice_marks[k];
			float x, y;
			if ((size_t)mk.tick >= count || !cam.Screen(PosOf(m.Sample(mk.tick)), x, y) || !Contains(frame.world_rect, x, y)) continue;
			s.notice_drawn.push_back((int)k); s.notice_xy.push_back(x); s.notice_xy.push_back(y);
			const float r0 = mk.unvouching ? dot : point_dot;
			d.Circle(x, y, r0 + cam.Px(kWorldNoticeRimPx), kOnAccent);
			d.Circle(x, y, r0, mk.unvouching ? kWarning : WithAlpha(kWarning, kWorldNoticePointAlpha));
			if (s.notice_pill[k].empty()) continue;
			const float h = Snap(cam.Px(kWorldPillH)), w = Snap(d.TextWidth(eFontSmall, s.notice_pill[k].c_str()) + 2 * cam.Px(kWorldPillPadX));
			SRect pill = MakeRect(Snap(x - w * 0.5f), Snap(y - lift - h), w, h);
			if (pill.x1 > frame.world_rect.x1) { pill.x0 -= pill.x1 - frame.world_rect.x1; pill.x1 = frame.world_rect.x1; }
			if (pill.x0 < frame.world_rect.x0) { pill.x1 += frame.world_rect.x0 - pill.x0; pill.x0 = frame.world_rect.x0; }
			bool clear = pill.y0 >= frame.world_rect.y0;
			for (size_t t = 0; t < taken.size() && clear; ++t) if (Overlaps(taken[t], pill)) clear = false;
			if (!clear) continue;          // a pill that would cover another one is left out: the dot and the hover stay
			taken.push_back(pill);
			d.Line(x, y - r0, x, pill.y1, cam.Px(kWorldNoticeLeaderPx), WithAlpha(kWarning, kWorldNoticeLeaderAlpha));
			PillIn(d, pill, s.notice_pill[k], WithAlpha(kPanelFill, kWorldPillAlpha), kWarning);
		}
		// The horizon (not the script's end): its reason, or its kind's words, at the last tick of the path.
		s.horizon_drawn_tick = -1;
		if (status.horizon != eHorizonNone && status.horizon != eHorizonEnd && count > 0)
		{
			const int at = (int)(status.tick < count ? status.tick : count - 1);
			if (s.horizon_key_tick != at || s.horizon_key_kind != (int)status.horizon || s.horizon_key_reason != status.reason)
			{
				s.horizon_key_tick = at; s.horizon_key_kind = (int)status.horizon; s.horizon_key_reason = status.reason;
				const char* kind = status.horizon == eHorizonDeath ? "The actor dies here" : status.horizon == eHorizonStall ? "The script stalls here"
					: status.horizon == eHorizonLimit ? "The prediction's limit" : "The prediction stops here";
				s.horizon_pill = Cp(status.reason.empty() ? std::string(kind) : "Prediction ends: " + status.reason);
			}
			float x, y;
			if (cam.Screen(PosOf(m.Sample((size_t)at)), x, y) && Contains(frame.world_rect, x, y))
			{
				const Color tint = status.horizon == eHorizonDeath ? kError : kWarning;
				d.Ring(x, y, cam.Px(kWorldNoticeDotR) + cam.Px(kWorldHorizonRingGapPx), cam.Px(kWorldHorizonRingPx), tint);
				const float h = Snap(cam.Px(kWorldPillH)), w = Snap(d.TextWidth(eFontSmall, s.horizon_pill.c_str()) + 2 * cam.Px(kWorldPillPadX));
				SRect pill = MakeRect(Snap(x - w * 0.5f), Snap(y + lift), w, h);
				if (pill.x1 > frame.world_rect.x1) { pill.x0 -= pill.x1 - frame.world_rect.x1; pill.x1 = frame.world_rect.x1; }
				if (pill.x0 < frame.world_rect.x0) { pill.x1 += frame.world_rect.x0 - pill.x0; pill.x0 = frame.world_rect.x0; }
				// Below its dot, and further down past the notices' pills it would cover.
				for (int pass = 0; pass < 8; ++pass)
				{
					bool moved = false;
					for (size_t t = 0; t < taken.size() && !moved; ++t)
						if (Overlaps(taken[t], pill)) { const float down = taken[t].y1 + Snap(cam.Px(kWorldLabelGap)) - pill.y0; pill.y0 += down; pill.y1 += down; moved = true; }
					if (!moved) break;
				}
				d.Line(x, y, x, pill.y0, cam.Px(kWorldNoticeLeaderPx), WithAlpha(tint, kWorldNoticeLeaderAlpha));
				PillIn(d, pill, s.horizon_pill, WithAlpha(kPanelFill, kWorldPillAlpha), tint);
				taken.push_back(pill);
				s.horizon_drawn_tick = at; s.horizon_xy[0] = x; s.horizon_xy[1] = y;
			}
		}
		// The script's finish when the game outside leaves lockstep after it: the tail is not covered.
		s.tail_drawn_tick = -1;
		const int finish = m.FinishTick();
		if (!info.tail_covered && finish >= 0 && (size_t)finish + 1 < count)
		{
			float x, y;
			if (cam.Screen(PosOf(m.Sample((size_t)finish)), x, y) && Contains(frame.world_rect, x, y))
			{
				d.Circle(x, y, cam.Px(kWorldNoticeDotR) + cam.Px(kWorldNoticeRimPx), kOnAccent);
				d.Circle(x, y, cam.Px(kWorldNoticeDotR), kTextDim);
				d.Text(eFontSmall, Snap(x + cam.Px(kWorldNoticeDotR) * 2), Snap(y - d.LineHeight(eFontSmall) * 0.5f), kTextDim, kWorldTailText);
				s.tail_drawn_tick = finish; s.tail_xy[0] = x; s.tail_xy[1] = y;
			}
		}
	}

	// Splits and reference points of the [editor] section (X15).
	{
		const SDocument& doc = m.Document();
		std::vector<SVec> refs;
		for (size_t i = 0; i < doc.editor.size(); ++i)
		{
			const std::string& key = doc.editor[i].first;
			if (key.compare(0, 6, "split_") == 0)
			{
				tasg::SZone z;
				if (!tasg::ParseZoneText(doc.editor[i].second, z)) continue;
				const SBox box = BoxFromZone(z);
				BoxFaces(out_3d, cam, box, WithAlpha(kCatMeasure, kWorldSplitFace));
				BoxEdges(out_3d, cam, box, cam.Px(kWorldRefLinePx), kCatMeasure, kWorldGateSeeThrough);
			}
			else if (key == "reference_path")
			{
				std::vector<std::string> parts;
				tasg::SplitPipeTokens(doc.editor[i].second, parts);
				for (size_t k = 0; k < parts.size(); ++k) { tasg::SVec3 p; if (tasg::ParseVector3(parts[k], p)) refs.push_back(V(p.x, p.y, p.z)); }
			}
		}
		for (size_t k = 0; k < refs.size(); ++k)
		{
			if (k > 0) Band2(out_3d, cam, refs[k - 1], refs[k], cam.Px(kWorldRefLinePx), kCatMeasure, kWorldSeeThrough);
			float x, y;
			if (cam.Screen(refs[k], x, y)) { d.Circle(x, y, cam.Px(kWorldRefDotR) + 1, kOnAccent); d.Circle(x, y, cam.Px(kWorldRefDotR), kCatMeasure); }
		}
	}

	// Jumps: marks at take-off and landing, the pill at the apex, the ring of a landing passed in play.
	if (m.Playing())
	{
		for (size_t i = 0; i < rows.size(); ++i)
			if (rows[i].is_jump && rows[i].tick_landing >= 0 && (unsigned)rows[i].tick_landing > s.last_playhead && (unsigned)rows[i].tick_landing <= playhead)
			{ s.ring_ticks.push_back(rows[i].tick_landing); s.ring_started.push_back(now); }
	}
	s.last_playhead = playhead;
	// The jump pills: what a pill shows is found once per path revision and row (SWorldJumpPill); a
	// steady frame reads no sample of a jump and builds no text, and a text is built only for a pill
	// whose apex is in view.
	if (s.jump_pills.size() != rows.size()) s.jump_pills.resize(rows.size());
	s.jump_shown.clear(); s.jump_shown_xy.clear();
	for (size_t i = 0; i < rows.size(); ++i)
	{
		const SNodeView& v = rows[i];
		if (!v.is_jump || !v.reached || v.tick < 0 || v.tick_landing < 0 || (size_t)v.tick_landing >= count) continue;
		SWorldJumpPill& pill = s.jump_pills[i];
		if (!pill.known || pill.tick != v.tick || pill.landing != v.tick_landing || pill.revision != m.PathRevision())
		{
			const SSample& a = m.Sample((size_t)v.tick);
			const SSample& b = m.Sample((size_t)v.tick_landing);
			size_t apex = (size_t)v.tick; float apex_y = a.pos[1], peak = 0;
			for (size_t t = (size_t)v.tick; t <= (size_t)v.tick_landing; ++t)
			{
				const SSample& sm = m.Sample(t);
				if (sm.pos[1] > apex_y) { apex = t; apex_y = sm.pos[1]; }
				const float hs = Horizontal(sm.vel);
				if (hs > peak) peak = hs;
			}
			const float dx = b.pos[0] - a.pos[0], dz = b.pos[2] - a.pos[2];
			pill.takeoff = PosOf(a); pill.land = PosOf(b); pill.apex = PosOf(m.Sample(apex));
			pill.length = sqrtf(dx * dx + dz * dz); pill.peak = peak;
			pill.tick = v.tick; pill.landing = v.tick_landing; pill.revision = m.PathRevision(); pill.known = true; pill.text_built = false;
		}
		GroundArc(out_3d, cam, pill.takeoff, kWorldMarkM, 0, 360, cam.Px(kWorldMarkPx), kCatMacro, kWorldSeeThrough);
		GroundArc(out_3d, cam, pill.land, kWorldMarkM, 0, 360, cam.Px(kWorldMarkPx), kCatMacro, kWorldSeeThrough);
		float ax, ay;
		if (!cam.Screen(pill.apex, ax, ay)) continue;
		s.jump_shown.push_back((int)i); s.jump_shown_xy.push_back(ax); s.jump_shown_xy.push_back(ay);
	}
	for (size_t k = 0; k < s.ring_ticks.size(); )
	{
		const float age = (float)(now - s.ring_started[k]);
		if (age < 0 || age > kWorldLandRingSeconds || (size_t)s.ring_ticks[k] >= count) { s.ring_ticks.erase(s.ring_ticks.begin() + k); s.ring_started.erase(s.ring_started.begin() + k); continue; }
		float x, y;
		if (cam.Screen(PosOf(m.Sample((size_t)s.ring_ticks[k])), x, y))
			d.Ring(x, y, cam.Px(kWorldLandRingPx) * age / kWorldLandRingSeconds + 1, cam.Px(kWorldLandRingLine), WithAlpha(kCatMacro, 1 - age / kWorldLandRingSeconds));
		++k;
	}

	// Thrown projectiles (design 2026-11-27-tas-fire-zoom-prediction, 5.4): every throw whose flight's box
	// is in view, dimmed like the trail when its sample is beyond SimulatedTo (an older text's). Its arc
	// a band in both passes through the flight's points, thinned like the trail (kept points at least
	// kWorldMinStepPx apart on the screen); a small ground ring at the first impact; at the end a
	// grenade's blast radius as a ground ring, a bolt's landing as a small one, and the end's pill (placed
	// with the labels below). While the playhead's sample lies in a flight, a marker at its point there,
	// with the fuse left for a grenade. Between the press and the throw the item is in hand: nothing.
	s.throw_drawn.clear(); s.throw_end_xy.clear(); s.fuse_throw = -1;
	{
		const size_t n = m.ThrowCount();
		if (s.throws.size() > n) s.throws.resize(n);
		const size_t sim_to = m.SimulatedTo();
		const float w = frame.screen_w, h = frame.screen_h, margin = cam.Px(kWorldCullMarginPx);
		const float arc_px = cam.Px(kWorldThrowPx), ring_px = cam.Px(kWorldThrowRingPx);
		for (size_t i = 0; i < n; ++i)
		{
			if (!m.ThrowAt(i, s.throw_scratch)) continue;
			if (i >= s.throws.size()) s.throws.resize(i + 1);
			SWorldThrowView& tv = s.throws[i];
			if (tv.view.f.points.empty() || !SameThrow(tv.view, s.throw_scratch)) MakeThrowView(s.throw_scratch, tv);
			const SThrowView& v = tv.view;
			const std::vector<SVec>& pts = v.f.points;
			if (pts.empty() || !BoxInView(cam.vp, tv.lo, tv.hi, 2 * margin / w, 2 * margin / h)) continue;
			s.throw_drawn.push_back((int)i);
			const Color c = WithAlpha(ThrowColor(v.t.kind), v.t.index >= sim_to ? kWorldOldAlpha : 1.f);
			// The arc: a point is kept when it stands kWorldMinStepPx from the last kept one on the screen;
			// a point behind the camera ends the run, and the flight's last point always closes it.
			bool open = false; float lx = 0, ly = 0; SVec last = pts[0];
			for (size_t k = 0; k < pts.size(); ++k)
			{
				float x, y;
				if (!cam.Screen(pts[k], x, y)) { open = false; continue; }
				if (!open) { open = true; last = pts[k]; lx = x; ly = y; continue; }
				if ((x - lx) * (x - lx) + (y - ly) * (y - ly) < kWorldMinStepPx * kWorldMinStepPx && k + 1 < pts.size()) continue;
				Band2(out_3d, cam, last, pts[k], arc_px, c, kWorldSeeThrough);
				last = pts[k]; lx = x; ly = y;
			}
			if (v.f.first_impact >= 0 && (size_t)v.f.first_impact < pts.size())
				GroundArc(out_3d, cam, pts[(size_t)v.f.first_impact], kWorldThrowImpactM, 0, 360, ring_px, c, kWorldSeeThrough);
			if (v.t.kind == kThrowGrenade && v.t.blast_r > 0 && !v.f.cut) GroundArc(out_3d, cam, v.f.end_pos, v.t.blast_r, 0, 360, ring_px, c, kWorldSeeThrough);
			else GroundArc(out_3d, cam, v.f.end_pos, kWorldThrowImpactM, 0, 360, ring_px, c, kWorldSeeThrough);
			float ex = 0, ey = 0;
			s.throw_end_xy.push_back(cam.Screen(v.f.end_pos, ex, ey) && Contains(frame.world_rect, ex, ey) ? ex : -1e9f);
			s.throw_end_xy.push_back(ey);
			// The flying projectile at the playhead's sample.
			if (playhead >= v.t.index && playhead <= v.f.end_index && (size_t)(playhead - v.t.index) < pts.size())
			{
				float fx, fy;
				if (!cam.Screen(pts[playhead - v.t.index], fx, fy)) continue;
				d.Circle(fx, fy, cam.Px(kWorldThrowMarkR) + cam.Px(kWorldThrowMarkRimPx), kOnAccent);
				d.Circle(fx, fy, cam.Px(kWorldThrowMarkR), c);
				// One count at a time: of the projectiles in the air at the playhead, the first grenade's
				// (a bolt thrown during a grenade's fuse has no count of its own).
				if (s.fuse_throw >= 0 && (v.t.kind != kThrowGrenade || s.throws[(size_t)s.fuse_throw].view.t.kind == kThrowGrenade)) continue;
				s.fuse_throw = (int)i; s.fuse_xy[0] = fx; s.fuse_xy[1] = fy;
				if (v.t.kind == kThrowGrenade)
				{
					// The fuse left: the fuse less the ticks flown since the throw (TickMs: the tick's whole ms). A flight that is not
					// cut and ends near its fuse ends at its explosion (design 2026-12-08-tas-grenade-prediction, N4; FuseLeftMs): the
					// ticks to its end, with a leading "~" for an uncertain fuse.
					bool at_explosion = false;
					const float left = FuseLeftMs(v.t, v.f, (unsigned)playhead, TickMs(m), &at_explosion);
					const int left_ms = left > 0 ? (int)(left + 0.5f) : 0;
					const bool about = at_explosion && v.f.fuse_uncertain;
					if (left_ms != s.fuse_left_ms || s.fuse_text.empty() || (s.fuse_text[0] == '~') != about)
					{
						char text[32];
						snprintf(text, sizeof(text), "%s%.1f s", about ? "~" : "", left_ms / 1000.0);
						s.fuse_text = text; s.fuse_left_ms = left_ms;
					}
				}
				else { s.fuse_text.clear(); s.fuse_left_ms = -1; }
			}
		}
	}

	// The intent ray of every row that sets the yaw.
	for (size_t i = 0; i < rows.size(); ++i)
	{
		float yaw;
		SVec from;
		if (YawItem(m, rows[i], &yaw) < 0 || !RowPlace(m, rows[i], from)) continue;
		float dx, dz; DirectionFromYaw(yaw, dx, dz);
		Band2(out_3d, cam, from, V(from.x + dx * kWorldIntentM, from.y, from.z + dz * kWorldIntentM), cam.Px(kWorldIntentPx), kCatLook, kWorldSeeThrough);
	}

	// Discs with their numbers and badges (spec X8). Rows whose discs would cover each other form a
	// group: up to kWorldDiscMaxGroup stand side by side around their samples with a leader line to
	// each, more become one disc with their count at the first row's sample; no disc stands more than
	// kWorldDiscReachDiameters diameters from its sample.
	const float radius = cam.Px(kWorldDiscR);
	{
		// The layout depends on the camera, the scale, the rows, the path and the selection only.
		float key[27];
		static_assert(sizeof(key) == sizeof(s.layout_key), "the layout key and its copy in the state");
		for (int k = 0; k < 16; ++k) key[k] = cam.vp.m[k];
		key[16] = frame.screen_w; key[17] = frame.screen_h; key[18] = f.c->Scale();
		{ const unsigned rev[2] = { m.PathRevision(), m.DocumentRevision() }; memcpy(&key[19], rev, sizeof(rev)); }   // by their bits, as the key is compared
		key[21] = (float)rows.size();
		key[22] = selected_row >= 0 ? (float)rows[selected_row].node : -1.f;
		key[23] = frame.world_rect.x0; key[24] = frame.world_rect.y0; key[25] = frame.world_rect.x1; key[26] = frame.world_rect.y1;
		if (!s.layout_valid || memcmp(key, s.layout_key, sizeof(key)) != 0)
		{
			LayoutDiscs(f, cam, s.badge_x, s.badge_line, s.badge_lines);
			const int selected_node = selected_row >= 0 ? rows[selected_row].node : -1;
			SRect own_badges = MakeRect(0, 0, 0, 0);
			s.badge_push_node = -1; s.badge_push_dx = 0;
			// The selected row's own badges move right, past every handle of its gate, the dial's knob and
			// its tag that they would touch.
			if (selected_node >= 0)
			{
				float obstacles[27]; SRect tag;
				const int count_o = GizmoObstacles(f, frame, obstacles, tag);
				for (size_t k = 0; k < s.disc_nodes.size() && k < s.badge_x.size(); ++k)
				{
					if (s.disc_nodes[k] != selected_node || s.disc_count[k] > 1) continue;
					SWorldRowFacts& fact = Facts(m, selected_node);
					if (!fact.badges_known) { NodeBadges(m, rows[selected_row], fact.badges); fact.badges_known = true; }
					if (fact.badges.empty()) continue;
					const float bw = BadgesWidth(f.c->Draw(), cam, fact.badges), bh = Snap(cam.Px(kWorldBadgeH)), clear = cam.Px(kWorldHandleClearPx);
					const float lines = s.badge_lines[k] > 1 ? (float)s.badge_lines[k] : 1.f;
					const float by = Snap(s.disc_xy[k * 2 + 1] - bh * 0.5f + (s.badge_line[k] - (lines - 1) * 0.5f) * (bh + Snap(cam.Px(kWorldBadgeGap))));
					const float home = s.badge_x[k];
					for (int pass = 0; pass < 10; ++pass)
					{
						const float bx = s.badge_x[k] + cam.Px(kWorldBadgeDx);
						bool moved = false;
						for (int o = 0; o < count_o && !moved; ++o)
						{
							const float cx = obstacles[o * 3], cy = obstacles[o * 3 + 1], rr = obstacles[o * 3 + 2] + clear;
							if (cx + rr > bx && cx - rr < bx + bw && cy + rr > by && cy - rr < by + bh) { s.badge_x[k] += cx + rr - bx; moved = true; }
						}
						if (!moved && Width(tag) > 0 && tag.x1 + clear > bx && tag.x0 - clear < bx + bw && tag.y1 + clear > by && tag.y0 - clear < by + bh) { s.badge_x[k] += tag.x1 + clear - bx; moved = true; }
						if (!moved) break;
					}
					s.badge_x[k] = Snap(s.badge_x[k]);
					s.badge_push_node = selected_node; s.badge_push_dx = s.badge_x[k] - home;
					own_badges = MakeRect(s.badge_x[k] + cam.Px(kWorldBadgeDx), by, bw, bh);
				}
			}
			// While the selected row shows a gizmo or a dial, the discs of other rows step back out of
			// it (their leaders run to their samples); the badges go with them.
			// The selected row's badges (placed above) are kept out of as well.
			float keep[15];
			int circles = GizmoKeepOut(f, frame, keep);
			if (Width(own_badges) > 0) { keep[circles * 3] = (own_badges.x0 + own_badges.x1) * 0.5f; keep[circles * 3 + 1] = (own_badges.y0 + own_badges.y1) * 0.5f; keep[circles * 3 + 2] = Width(own_badges) * 0.5f; ++circles; }
			for (int pass = 0; pass < 3 && circles > 0; ++pass)
				for (size_t k = 0; k < s.disc_nodes.size(); ++k)
				{
					if (s.disc_nodes[k] == selected_node) continue;
					for (int c = 0; c < circles; ++c)
					{
						float dx = s.disc_xy[k * 2] - keep[c * 3], dy = s.disc_xy[k * 2 + 1] - keep[c * 3 + 1];
						const float least = keep[c * 3 + 2] + radius + cam.Px(kWorldGizmoClearPx), dist = sqrtf(dx * dx + dy * dy);
						if (dist >= least) continue;
						if (dist < 0.5f) { dx = 1; dy = 0; } else { dx /= dist; dy /= dist; }
						const float nx = Snap(keep[c * 3] + dx * least), ny = Snap(keep[c * 3 + 1] + dy * least);
						if (k < s.badge_x.size()) s.badge_x[k] += nx - s.disc_xy[k * 2];
						s.disc_xy[k * 2] = nx; s.disc_xy[k * 2 + 1] = ny;
					}
				}
			// A disc (with its badges) that would lie under the top bar or a panel stands inside the
			// world's rectangle instead, its leader still running to its sample; a disc whose sample is
			// farther outside than a disc may stand from it (kWorldDiscReachDiameters) is left out.
			const SRect& world = frame.world_rect;
			const float edge = cam.Px(kWorldDiscSelR) + cam.Px(kWorldDiscSelRing), reach = kWorldDiscReachDiameters * 2 * cam.Px(kWorldDiscR);
			{
				size_t kept = 0;
				for (size_t k = 0; k < s.disc_nodes.size(); ++k)
				{
					const float ax = s.disc_anchor[k * 2], ay = s.disc_anchor[k * 2 + 1];
					if (!Contains(Inset(world, -reach), ax, ay)) continue;
					s.disc_nodes[kept] = s.disc_nodes[k]; s.disc_count[kept] = s.disc_count[k]; s.disc_group_from[kept] = s.disc_group_from[k];
					for (int c = 0; c < 2; ++c) { s.disc_xy[kept * 2 + c] = s.disc_xy[k * 2 + c]; s.disc_anchor[kept * 2 + c] = s.disc_anchor[k * 2 + c]; }
					if (k < s.badge_x.size()) { s.badge_x[kept] = s.badge_x[k]; s.badge_line[kept] = s.badge_line[k]; s.badge_lines[kept] = s.badge_lines[k]; }
					++kept;
				}
				s.disc_nodes.resize(kept); s.disc_count.resize(kept); s.disc_group_from.resize(kept); s.disc_xy.resize(kept * 2); s.disc_anchor.resize(kept * 2);
				if (s.badge_x.size() > kept) { s.badge_x.resize(kept); s.badge_line.resize(kept); s.badge_lines.resize(kept); }
			}
			for (size_t k = 0; k < s.disc_nodes.size(); ++k)
			{
				float right = edge;
				if (s.disc_count[k] <= 1 && k < s.badge_x.size())
				{
					const int row = RowOfNode(rows, s.disc_nodes[k]);
					SWorldRowFacts& fact = Facts(m, rows[row].node);
					if (!fact.badges_known) { NodeBadges(m, rows[row], fact.badges); fact.badges_known = true; }
					if (!fact.badges.empty()) { const float end = s.badge_x[k] + cam.Px(kWorldBadgeDx) + BadgesWidth(f.c->Draw(), cam, fact.badges) - s.disc_xy[k * 2]; if (end > right) right = end; }
				}
				float x = s.disc_xy[k * 2], y = s.disc_xy[k * 2 + 1];
				if (x + right > world.x1) x = world.x1 - right;
				if (x - edge < world.x0) x = world.x0 + edge;
				if (y + edge > world.y1) y = world.y1 - edge;
				if (y - edge < world.y0) y = world.y0 + edge;
				x = Snap(x); y = Snap(y);
				if (k < s.badge_x.size()) s.badge_x[k] += x - s.disc_xy[k * 2];
				s.disc_xy[k * 2] = x; s.disc_xy[k * 2 + 1] = y;
			}
			memcpy(s.layout_key, key, sizeof(key)); s.layout_valid = true;
		}
	}
	const std::vector<float>& badge_x = s.badge_x; const std::vector<int>& badge_line = s.badge_line;
	const std::vector<int>& badge_lines = s.badge_lines;
	const bool placing = drag.active ? drop_free : f.view->armed_element >= 0 && f.view->armed_element != eElRuler && free;
	int hot_disc_node = -1;
	const SPlace& preview = PreviewPlace(f, cam, query, placing, drag.active ? drag.element_id : f.view->armed_element, mx, my);
	if (preview.valid && preview.on_node) hot_disc_node = preview.node;
	// The jump labels: each stands kWorldPillLift above its apex and moves up along its leader until
	// it is clear of every disc (with its badges) and of the labels placed before it; one that would
	// leave the world (or whose apex is outside it) is left out, never cut.
	{
		const SRect& world = frame.world_rect;
		const float edge = cam.Px(kWorldDiscSelR) + cam.Px(kWorldDiscSelRing), gap = Snap(cam.Px(kWorldLabelGap));
		std::vector<SRect>& taken = s.label_taken;
		taken.clear();
		taken.insert(taken.end(), s.notice_taken.begin(), s.notice_taken.end());     // the pills of the notices and the horizon (plan 3 Task 24)
		for (size_t k = 0; k < s.disc_nodes.size(); ++k)
		{
			const float x = s.disc_xy[k * 2], y = s.disc_xy[k * 2 + 1];
			float x1 = x + edge;
			if (s.disc_count[k] <= 1 && k < s.badge_x.size())
			{
				const int row = RowOfNode(rows, s.disc_nodes[k]);
				SWorldRowFacts& fact = Facts(m, rows[row].node);
				if (!fact.badges_known) { NodeBadges(m, rows[row], fact.badges); fact.badges_known = true; }
				if (!fact.badges.empty()) { const float end = s.badge_x[k] + cam.Px(kWorldBadgeDx) + BadgesWidth(d, cam, fact.badges); if (end > x1) x1 = end; }
			}
			const float lines = k < s.badge_lines.size() && s.badge_lines[k] > 1 ? (float)s.badge_lines[k] : 1.f;
			const float half_h = edge > lines * 0.5f * (cam.Px(kWorldBadgeH) + cam.Px(kWorldBadgeGap)) ? edge : lines * 0.5f * (cam.Px(kWorldBadgeH) + cam.Px(kWorldBadgeGap));
			taken.push_back(MakeRect(x - edge, y - half_h, x1 - (x - edge), half_h * 2));
		}
		const float h = Snap(cam.Px(kWorldPillH));
		// The pill that leads: the selected row's jump, else the next jump at or after the playhead
		// (one in the air counts); the others step back to kWorldPillOtherAlpha of their opacity.
		int lead = selected_row >= 0 && rows[selected_row].is_jump ? selected_row : -1;
		for (size_t i = 0; i < rows.size() && lead < 0; ++i)
			if (rows[i].is_jump && rows[i].reached && rows[i].tick_landing >= 0 && (unsigned)rows[i].tick_landing >= m.Playhead()) lead = (int)i;
		for (size_t i = 0; i < s.jump_shown.size(); ++i)
		{
			const float lax = s.jump_shown_xy[i * 2], lay = s.jump_shown_xy[i * 2 + 1];
			if (!Contains(world, lax, lay)) continue;
			SWorldJumpPill& pill = s.jump_pills[s.jump_shown[i]];
			if (!pill.text_built)
			{
				char text[96];
				snprintf(text, sizeof(text), "jump %.3f m%s%.3f m/s", pill.length, kDotUtf8, pill.peak);
				Utf8ToCp1251(text, pill.text); pill.text_built = true;
			}
			const std::string& text = pill.text;
			const float w = Snap(d.TextWidth(eFontSmall, text.c_str()) + 2 * cam.Px(kWorldPillPadX));
			SRect r = MakeRect(Snap(lax - w * 0.5f), Snap(lay - cam.Px(kWorldPillLift)) - h, w, h);
			if (r.x1 > world.x1) { r.x0 -= r.x1 - world.x1; r.x1 = world.x1; }
			if (r.x0 < world.x0) { r.x1 += world.x0 - r.x0; r.x0 = world.x0; }
			for (bool moved = true; moved && r.y0 >= world.y0; )
			{
				moved = false;
				for (size_t k = 0; k < taken.size(); ++k)
					if (Overlaps(r, Inset(taken[k], -gap * 0.5f))) { const float up = Snap(taken[k].y0 - gap) - r.y1; r.y0 += up; r.y1 += up; moved = true; }
			}
			if (r.y0 < world.y0) continue;
			const float a = s.jump_shown[i] == lead ? 1.f : kWorldPillOtherAlpha;
			// The leader runs down to the apex and leaves out where it would cross a notice's or the
			// horizon's pill (the label moved up past them).
			{
				const float lx = Snap(lax) + 0.5f, bottom = lay - cam.Px(kWorldTrailPx);
				float top = r.y1;
				while (top < bottom)
				{
					float cut0 = bottom, cut1 = bottom;          // the first pill below top that the leader meets
					for (size_t k = 0; k < s.notice_taken.size(); ++k)
					{
						const SRect& p = s.notice_taken[k];
						if (lx < p.x0 || lx > p.x1 || p.y1 <= top || p.y0 >= cut0) continue;
						cut0 = p.y0 > top ? p.y0 : top; cut1 = p.y1;
					}
					if (cut0 > top) DashedLine(d, lx, top, lx, cut0, cam.Px(kWorldLeaderDash), cam.Px(kWorldLeaderGap), 1, WithAlpha(kTextDim, a));
					top = cut1 > top ? cut1 : bottom;
				}
			}
			PillIn(d, r, text, WithAlpha(kOnAccent, kWorldPillAlpha), WithAlpha(kText, a));      // the fill stays solid: only the ink and the leader step back
			taken.push_back(r);
		}
		// The pills of the throws (design 5.4): the fuse left above the flying grenade, and each end's
		// pill above its point; each moves up past what is taken, and one that would leave the world is
		// left out (its ring and marker stay).
		s.throw_pills.clear(); s.throw_pill_of.clear();
		const float lift = Snap(cam.Px(kWorldThrowPillLift));
		for (int pass = 0; pass < 2; ++pass)
		{
			const size_t pills = pass == 0 ? (s.fuse_throw >= 0 && !s.fuse_text.empty() ? 1u : 0u) : s.throw_drawn.size();
			for (size_t k = 0; k < pills; ++k)
			{
				const int which = pass == 0 ? s.fuse_throw : s.throw_drawn[k];
				const float px = pass == 0 ? s.fuse_xy[0] : s.throw_end_xy[k * 2], py = pass == 0 ? s.fuse_xy[1] : s.throw_end_xy[k * 2 + 1];
				if (px < -1e8f) continue;
				const SThrowView& v = s.throws[(size_t)which].view;
				const std::string& text = pass == 0 ? s.fuse_text : s.throws[(size_t)which].pill;
				const Color ink = WithAlpha(ThrowColor(v.t.kind), v.t.index >= m.SimulatedTo() ? kWorldOldAlpha : 1.f);
				const float w = Snap(d.TextWidth(eFontSmall, text.c_str()) + 2 * cam.Px(kWorldPillPadX));
				SRect r = MakeRect(Snap(px - w * 0.5f), Snap(py - lift) - h, w, h);
				if (r.x1 > world.x1) { r.x0 -= r.x1 - world.x1; r.x1 = world.x1; }
				if (r.x0 < world.x0) { r.x1 += world.x0 - r.x0; r.x0 = world.x0; }
				for (bool moved = true; moved && r.y0 >= world.y0; )
				{
					moved = false;
					for (size_t t = 0; t < taken.size(); ++t)
						if (Overlaps(r, Inset(taken[t], -gap * 0.5f))) { const float up = Snap(taken[t].y0 - gap) - r.y1; r.y0 += up; r.y1 += up; moved = true; }
				}
				if (r.y0 < world.y0) continue;
				d.Line(Snap(px) + 0.5f, py, Snap(px) + 0.5f, r.y1, cam.Px(kWorldNoticeLeaderPx), WithAlpha(ink, kWorldNoticeLeaderAlpha));
				PillIn(d, r, text, WithAlpha(kPanelFill, kWorldPillAlpha), ink);
				taken.push_back(r);
				s.throw_pills.push_back(r); s.throw_pill_of.push_back(which);
			}
		}
	}
	for (size_t k = 0; k < s.disc_nodes.size(); ++k)
	{
		// Leaders first, so that no disc is crossed by another's leader.
		const float x = s.disc_xy[k * 2], y = s.disc_xy[k * 2 + 1], ax = s.disc_anchor[k * 2], ay = s.disc_anchor[k * 2 + 1];
		if ((x - ax) * (x - ax) + (y - ay) * (y - ay) <= radius * radius * 0.25f) continue;
		d.Line(ax, ay, x, y, cam.Px(kWorldDiscLeaderPx), kWorldDiscLeader);
		d.Circle(ax, ay, cam.Px(kWorldDiscAnchorR), kWorldDiscLeader);
	}
	for (size_t k = 0; k < s.disc_nodes.size(); ++k)
	{
		const int row = RowOfNode(rows, s.disc_nodes[k]);
		const SNodeView& v = rows[row];
		const float x = s.disc_xy[k * 2], y = s.disc_xy[k * 2 + 1];
		const int many = s.disc_count[k];
		float pop = 1;
		const float age = (float)(now - s.placed_time);
		if (v.node == s.placed_node && age >= 0 && age < kPlacePulseSeconds)
		{
			const float u = age / kPlacePulseSeconds;
			pop = u < 0.5f ? kWorldPopFrom + (kWorldPopScale - kWorldPopFrom) * (u / 0.5f) : kWorldPopScale + (1 - kWorldPopScale) * ((u - 0.5f) / 0.5f);
		}
		const float r = radius * pop, ring = cam.Px(kWorldDiscRing);
		const bool sel = IsSelected(f, v.node);
		char number[16];
		snprintf(number, sizeof(number), "%d", many > 1 ? many : row + 1);
		// A number wider than the disc makes it a pill (three digits).
		const float text_w = d.TextWidth(eFontSmall, number), half_w = text_w * 0.5f + cam.Px(kWorldBadgePadX) > r ? Snap(text_w * 0.5f + cam.Px(kWorldBadgePadX)) : r;
		const float grow = cam.Px(kWorldDiscSelR - kWorldDiscR) * pop;
		if (sel)
		{
			const float pulse = 1 - kWorldPulseDepth * 0.5f * (1 + sinf((float)(now * 2 * kPi * kWorldPulseHz)));
			const float sel_ring = cam.Px(kWorldDiscSelRing);
			DiscShapeLine(d, x, y, half_w + grow, r + grow, sel_ring, WithAlpha(kAccent, kWorldDiscSelAlpha * pulse));
			// A dark line along the ring's inner edge keeps it apart from cyan discs, gates and the yaw ring.
			DiscShapeLine(d, x, y, half_w + grow - sel_ring * 0.5f - 0.5f, r + grow - sel_ring * 0.5f - 0.5f, 1, kOnAccent);
		}
		// Hover is a thin, fainter ring: weaker than the selection.
		if (v.node == hot_disc_node) DiscShapeLine(d, x, y, half_w + grow, r + grow, cam.Px(kFocusLineW), WithAlpha(kAccentHot, kWorldDiscHotAlpha));
		if (many > 1)
		{
			// A stack: the rows behind the first one.
			const float st = cam.Px(kWorldDiscStackPx);
			for (int b = 2; b >= 1; --b)
			{
				DiscShape(d, x + st * b, y - st * b, half_w, r, Mix(kOnAccent, v.color, kWorldDiscStackAlpha));
				DiscShapeLine(d, x + st * b, y - st * b, half_w - ring * 0.5f, r - ring * 0.5f, ring * 0.5f, kOnAccent);
			}
		}
		// The disc is filled with its category's colour, the number dark on it, the edge a darker shade.
		DiscShape(d, x, y, half_w, r, v.color);
		DiscShapeLine(d, x, y, half_w - ring * 0.5f, r - ring * 0.5f, ring, sel ? kWhite : Mix(v.color, kOnAccent, kWorldDiscEdgeShade));
		d.TextIn(eFontSmall, MakeRect(x - half_w, y - r, 2 * half_w, 2 * r), 0, 0, kOnAccent, number);
		if (many > 1) continue;
		// Badges at the right of the disc, or of its group (one line per row of the group).
		SWorldRowFacts& fact = Facts(m, v.node);
		if (!fact.badges_known) { NodeBadges(m, v, fact.badges); fact.badges_known = true; }
		const std::vector<SWorldBadge>& badges = fact.badges;
		float bx = Snap(badge_x[k] + cam.Px(kWorldBadgeDx));
		const float bh = Snap(cam.Px(kWorldBadgeH)), by = Snap(y - bh * 0.5f + (badge_line[k] - (badge_lines[k] - 1) * 0.5f) * (bh + Snap(cam.Px(kWorldBadgeGap))));
		// Badges pushed farther than one disc radius (past the selected row's gizmo) keep a
		// one-pixel leader line to their disc.
		if (!badges.empty() && v.node == s.badge_push_node && s.badge_push_dx > r) d.Line(x + half_w, Snap(by + bh * 0.5f) + 0.5f, bx, Snap(by + bh * 0.5f) + 0.5f, 1, kWorldDiscLeader);
		for (size_t b = 0; b < badges.size(); ++b)
		{
			const SWorldBadge& badge = badges[b];
			const float content = badge.icon != eIconCount ? bh - 2 : d.TextWidth(eFontSmall, badge.text.c_str());
			const float bw = Snap(content + 2 * cam.Px(kWorldBadgePadX));
			const SRect br = MakeRect(bx, by, bw < bh ? bh : bw, bh);
			d.RoundRect(br, Snap(bh * 0.5f), WithAlpha(kOnAccent, kWorldBadgeFill));
			// Filled means pressed, hollow means released: a released badge has only an outline of its colour.
			if (badge.released) d.RoundRectLine(br, Snap(bh * 0.5f), 1, WithAlpha(badge.color, kWorldBadgeReleasedLine));
			else d.RoundRect(br, Snap(bh * 0.5f), WithAlpha(badge.color, kWorldBadgeTint));
			const Color ink = badge.released ? kTextDim : Mix(badge.color, kWhite, kChipInkMix);
			if (badge.icon != eIconCount) d.Icon(badge.icon, (br.x0 + br.x1) * 0.5f, (br.y0 + br.y1) * 0.5f, bh - 2, ink);
			else d.TextIn(eFontSmall, br, 0, 0, ink, badge.text.c_str());
			bx = br.x1 + Snap(cam.Px(kWorldBadgeGap));
		}
	}

	// Handles of the selected gate and the world dial, over the discs.
	DrawGizmos(f, frame, out_3d);

	// Ghosts: at the playhead when the actor is not there (K14) or when the level's solid geometry
	// hides the middle of its body from the camera (RaySolid: bushes do not count; the play test's
	// P12: at the end of the Bar path a bank between the follow camera and the actor hid it, and the
	// view showed only the ground), and at the hovered tick.
	s.ghost_tick = -1; s.ghost_playhead_tick = -1;
	// A re-simulation may not have reached the playhead yet (its samples from the changed tick on are
	// made anew): there is no ghost until it has.
	if (playhead < count)
	{
		const size_t at = playhead;
		bool hidden = !m.ActorAtPlayhead();
		if (!hidden)
		{
			const SVec body = Add(PosOf(m.Sample(at)), V(0, kWorldGhostH * 0.5f, 0)), to = Sub(body, frame.eye);
			const float length = Length(to);
			const SVec unit = length > 0 ? Scale(to, 1 / length) : to;
			float distance = 0, normal[3];
			const float origin[3] = { frame.eye.x, frame.eye.y, frame.eye.z }, direction[3] = { unit.x, unit.y, unit.z };
			hidden = length > 0 && query.RaySolid(origin, direction, length, distance, normal);
		}
		if (hidden) { s.ghost_playhead_tick = (int)at; Capsule(out_3d, cam, m.Sample(at), kText); }
	}
	// The compared path (spec 13 Compare): a second, thinner trail in kStatsCompare by the main
	// trail's stride rule (CompareTrail), and during play its ghost at the playhead's time.
	s.compare_ghost_tick = -1;
	if (ComparisonShown())
	{
		const CPath& other = PanelState().cmp_path;
		const size_t n = other.Size();
		CompareTrail(out_3d, cam, other, PanelState().cmp_generation);
		if (m.Playing() && n)
		{
			s.compare_ghost_tick = (int)(playhead < n ? playhead : n - 1);
			Capsule(out_3d, cam, other.At((size_t)s.compare_ghost_tick), kStatsCompare);
		}
	}
	// The pointer over a notice mark or the horizon's marker: its whole reason.
	int hovered_notice = -1;
	bool hovered_horizon = false;
	if (free && !placing && (s.drag == eWorldDragNone || s.drag == eWorldDragClick) && DiscAt(s, mx, my, cam.Px(kWorldDiscR + kWorldHitPadPx)) < 0)
	{
		const float reach = cam.Px(kWorldNoticeDotR + kWorldHitPadPx);
		for (size_t k = 0; k < s.notice_drawn.size() && hovered_notice < 0; ++k)
			if (fabsf(s.notice_xy[k * 2] - mx) <= reach && fabsf(s.notice_xy[k * 2 + 1] - my) <= reach) hovered_notice = s.notice_drawn[k];
		if (hovered_notice >= 0)
		{
			const Color ink = kWarning;
			TipBox(over, cam, mx, my, &s.notice_tip[hovered_notice], &ink, 1);
		}
		else if (s.horizon_drawn_tick >= 0 && fabsf(s.horizon_xy[0] - mx) <= reach && fabsf(s.horizon_xy[1] - my) <= reach)
		{
			hovered_horizon = true;
			const Color ink = kWarning;
			TipBox(over, cam, mx, my, &s.horizon_pill, &ink, 1);
		}
	}
	if (hovered_notice < 0 && !hovered_horizon && free && !placing && (s.drag == eWorldDragNone || s.drag == eWorldDragClick) && DiscAt(s, mx, my, cam.Px(kWorldDiscR + kWorldHitPadPx)) < 0)
	{
		out.hover_tick = PickTick(m, cam, mx, my, cam.Px(kWorldTrailPickPx));
		if (out.hover_tick >= 0)
		{
			const SSample& smp = m.Sample((size_t)out.hover_tick);
			s.ghost_tick = out.hover_tick;
			Capsule(out_3d, cam, smp, kText);
			char line0[96], line1[96];
			const unsigned t0 = count ? m.Sample(0).time_ms : 0;
			snprintf(line0, sizeof(line0), "tick %d%s%.3f s", out.hover_tick, kDotUtf8, (smp.time_ms - t0) / 1000.f);
			snprintf(line1, sizeof(line1), "%.3f m/s%s%.3f m above ground", Horizontal(smp.vel), kDotUtf8, AboveGround(query, smp));
			const std::string lines[2] = { Cp(line0), Cp(line1) };
			const Color inks[2] = { kText, kTextDim };
			TipBox(over, cam, mx, my, lines, inks, 2);
		}
	}

	// Where a dragged or armed element would land: a ghost gate, or a mark on the trail.
	if (preview.valid && !preview.on_node)
	{
		if (preview.ghost)
		{
			const SBox box = BoxFromZone(preview.zone);
			BoxFaces(out_3d, cam, box, WithAlpha(kAccent, kWorldGateFaceSel));
			BoxEdges(out_3d, cam, box, cam.Px(kWorldGateEdgePx), kAccentHot, kWorldGateSeeThrough);
		}
		if (preview.trail_tick >= 0)
		{
			float x, y;
			if (cam.Screen(PosOf(m.Sample((size_t)preview.trail_tick)), x, y))
			{
				d.Ring(x, y, cam.Px(kWorldDropMarkR), cam.Px(kWorldDropMarkRing), kAccentHot); d.Circle(x, y, cam.Px(kWorldDiscRing), kAccentHot);
				if (preview.after_jump)            // the drop goes to the jump's end, not into it
					d.Text(eFontSmall, Snap(x + cam.Px(kWorldDiscR)), Snap(y - d.LineHeight(eFontSmall) * 0.5f), kAccentText, "after the jump");
			}
		}
	}

	// The ruler (X15): the line from a to b (to the pointer while b is not set), its length at the middle.
	if (f.view->ruler_on && f.view->ruler_points >= 1)
	{
		const SVec a = V(f.view->ruler_a[0], f.view->ruler_a[1], f.view->ruler_a[2]);
		SVec b = V(f.view->ruler_b[0], f.view->ruler_b[1], f.view->ruler_b[2]);
		bool has_b = f.view->ruler_points >= 2;
		if (!has_b && inside) has_b = RulerPoint(f, cam, query, mx, my, b);
		float ax, ay;
		if (cam.Screen(a, ax, ay)) d.Circle(ax, ay, cam.Px(kWorldRefDotR), kCatMeasure);
		if (has_b)
		{
			out_3d.Line(true, a, b, kCatMeasure);
			float bx, by, cx, cy;
			if (cam.Screen(b, bx, by)) d.Circle(bx, by, cam.Px(kWorldRefDotR), kCatMeasure);
			if (cam.Screen(Scale(Add(a, b), 0.5f), cx, cy))
			{
				char text[48];
				snprintf(text, sizeof(text), "%.3f m", Length(Sub(b, a)));
				const float tw = d.TextWidth(eFontSmall, text), th = d.LineHeight(eFontSmall);
				const SRect pill = { Snap(cx - tw * 0.5f) - cam.Px(kWorldBadgePadX), Snap(cy - th * 0.5f) - cam.Px(kWorldBadgePadX) * 0.5f,
				                     Snap(cx + tw * 0.5f) + cam.Px(kWorldBadgePadX), Snap(cy + th * 0.5f) + cam.Px(kWorldBadgePadX) * 0.5f };
				d.RoundRect(pill, Height(pill) * 0.5f, WithAlpha(kPanelFill, kWorldPillAlpha));
				d.TextIn(eFontSmall, pill, 0, 0, kCatMeasure, text);
			}
		}
	}

	// The bubble of a yaw drag (X7): the value and what changed since the drag began.
	if ((s.drag == eWorldDragDial || s.drag == eWorldDragAlt) && s.moved && s.drag_row >= 0)
	{
		const int row = RowOfNode(rows, s.drag_row);
		float yaw = s.value_start;
		if (row >= 0) DragYawItem(m, rows[row], &yaw);
		bool has; float length; int landing;
		NextJump(m, rows, row, has, length, landing);
		const int last = (int)count - 1;
		char text[160];
		if (has && s.bubble_jump)
			snprintf(text, sizeof(text), "yaw %.3f%sjump %.3f m (%+.3f)%slands %d (%+d)%sends %d (%+d)", yaw, kDotUtf8, length, length - s.bubble_jump_m, kDotUtf8, landing, landing - s.bubble_landing, kDotUtf8, last, last - s.bubble_last);
		else
			snprintf(text, sizeof(text), "yaw %.3f%sends %d (%+d)", yaw, kDotUtf8, last, last - s.bubble_last);
		const std::string line = Cp(text);
		const Color ink = kText;
		TipBox(over, cam, mx, my, &line, &ink, 1);
	}

	d.PopClip();
	over.PopClip();
}

}
