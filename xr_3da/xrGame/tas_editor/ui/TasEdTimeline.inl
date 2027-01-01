// Definitions of the timeline panel of ui/TasEdPanels.h. Compiled once per program, after
// TasEdLayout.inl and core/TasEdTimelineMath.inl.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <climits>
#include <algorithm>
#include <map>
#include "TasEdPanels.h"

namespace tased {

namespace timeline_panel_detail {

using namespace ui;

struct SPoint { float x, y; unsigned tick; float speed; };

inline float HorizontalSpeed(const SSample& s) { return sqrtf(s.vel[0] * s.vel[0] + s.vel[2] * s.vel[2]); }
inline const SSample& SampleOf(const IEditorModel& model, bool live, size_t tick) { return live ? model.LiveSample(tick) : model.Sample(tick); }

// A whole tick on the path (0 when there is no path).
inline unsigned SnapTick(float tick, size_t count)
{
	if (count == 0) return 0;
	float t = floorf(tick + 0.5f);
	if (t < 0.f) t = 0.f;
	if (t > (float)(count - 1)) t = (float)(count - 1);
	return (unsigned)t;
}

// The tick under the pointer for placing an element: the whole tick, not clamped to the path (a tick
// past the end of a path that still grows lies beyond the front; the model decides, see PlaceAtTickEdits).
inline int PlaceTickAt(float tick)
{
	float t = floorf(tick + 0.5f);
	if (t < 0.f) t = 0.f;
	if (t > 1.0e9f) t = 1.0e9f;
	return (int)t;
}

// The samples that a map shows, one more at each side so that the line enters and leaves the panel.
inline bool VisibleRange(const STimelineMap& m, size_t count, size_t& out_lo, size_t& out_hi)
{
	if (count == 0) return false;
	float lo = floorf(m.first_tick) - 1.f, hi = ceilf(m.first_tick + m.ticks_visible) + 1.f;
	if (lo < 0.f) lo = 0.f;
	if (hi > (float)(count - 1)) hi = (float)(count - 1);
	if (lo > hi) return false;
	out_lo = (size_t)lo; out_hi = (size_t)hi;
	return true;
}

inline float TopSpeed(const IEditorModel& model)
{
	float top = kTimelineMinTopSpeed;
	for (size_t i = 0, n = model.SampleCount(); i < n; ++i) { const float v = HorizontalSpeed(model.Sample(i)); if (v > top) top = v; }
	for (size_t i = 0, n = model.LiveSampleCount(); i < n; ++i) { const float v = HorizontalSpeed(model.LiveSample(i)); if (v > top) top = v; }
	return top;
}

// The points of a speed line: the samples of the visible ticks are grouped by pixel column (by
// bucket_px columns when the line would otherwise have more than kTimelineMaxLinePoints points),
// and a group gives its lowest and its highest speed in the order of their ticks (one point when
// they are the same). Where there are fewer samples than columns, every sample is a point.
inline void SpeedPoints(const IEditorModel& model, bool live, const STimelineMap& m, float y_base, float y_height, float top, float bucket_px, std::vector<SPoint>& out)
{
	out.clear();
	const size_t count = live ? model.LiveSampleCount() : model.SampleCount();
	size_t lo = 0, hi = 0;
	if (!VisibleRange(m, count, lo, hi) || !(top > 0.f)) return;
	bool have = false;
	float key = 0, min_v = 0, max_v = 0;
	unsigned min_t = 0, max_t = 0;
	for (size_t i = lo; i <= hi + 1; ++i)
	{
		float v = 0, k = 0;
		const bool more = i <= hi;
		if (more)
		{
			v = HorizontalSpeed(SampleOf(model, live, i));
			k = floorf((TickToX(m, (float)i) - m.x0) / bucket_px);
		}
		if (have && (!more || k != key))
		{
			SPoint a = { 0, y_base - min_v / top * y_height, min_t, min_v }, b = { 0, y_base - max_v / top * y_height, max_t, max_v };
			a.x = TickToX(m, (float)min_t); b.x = TickToX(m, (float)max_t);
			if (min_v == max_v) out.push_back(b);
			else if (min_t < max_t) { out.push_back(a); out.push_back(b); }
			else { out.push_back(b); out.push_back(a); }
			have = false;
		}
		if (!more) break;
		if (!have) { have = true; key = k; min_v = max_v = v; min_t = max_t = (unsigned)i; }
		else
		{
			if (v < min_v) { min_v = v; min_t = (unsigned)i; }
			if (v >= max_v) { max_v = v; max_t = (unsigned)i; }
		}
	}
}

// A polyline of the points; what is at or beyond tick dim_from is drawn at kTimelineDimAlpha.
inline void DrawSpeedLine(ui::CDrawList& d, const std::vector<SPoint>& pts, unsigned dim_from, float thickness, ui::Color color, std::vector<float>& xy)
{
	const size_t n = pts.size();
	if (n < 2) return;
	size_t k = 0;
	while (k < n && pts[k].tick < dim_from) ++k;
	const size_t normal_end = k;                                       // the points before the border; the segment that crosses it is the dim one's
	if (normal_end >= 2)
	{
		xy.clear();
		for (size_t i = 0; i < normal_end; ++i) { xy.push_back(pts[i].x); xy.push_back(pts[i].y); }
		d.Polyline(&xy[0], (int)normal_end, thickness, color, false);
	}
	if (k < n)
	{
		const size_t from = k == 0 ? 0 : k - 1;
		if (n - from >= 2)
		{
			xy.clear();
			for (size_t i = from; i < n; ++i) { xy.push_back(pts[i].x); xy.push_back(pts[i].y); }
			d.Polyline(&xy[0], (int)(n - from), thickness, ui::WithAlpha(color, kTimelineDimAlpha), false);
		}
	}
}

// The polyline in pieces about ramp_px wide, each in the trail's colour (SpeedColor) of the mean
// speed of its points, so that the graph and the trail in the world speak one colour language; a
// piece ends at tick dim_from too, and what is at or beyond it is drawn at kTimelineDimAlpha. Pieces
// share their end points, and their number is bounded by the width, not by the points.
inline void DrawSpeedLineRamp(ui::CDrawList& d, const std::vector<SPoint>& pts, unsigned dim_from, float thickness, float ramp_px, std::vector<float>& xy)
{
	const size_t n = pts.size();
	if (n < 2) return;
	size_t first = 0;
	while (first + 1 < n)
	{
		const bool dim = pts[first + 1].tick >= dim_from;
		xy.clear();
		xy.push_back(pts[first].x); xy.push_back(pts[first].y);
		float sum = pts[first].speed;
		size_t last = first;
		while (last + 1 < n)
		{
			const SPoint& b = pts[last + 1];
			if ((b.tick >= dim_from) != dim) break;
			xy.push_back(b.x); xy.push_back(b.y); sum += b.speed;
			++last;
			if (b.x - pts[first].x >= ramp_px) break;
		}
		const ui::Color c = ui::SpeedColor(sum / (float)(last - first + 1));
		d.Polyline(&xy[0], (int)(last - first + 1), thickness, dim ? ui::WithAlpha(c, kTimelineDimAlpha) : c, false);
		first = last;
	}
}

// The area under the graph as strips of at most kTimelineMaxFillStrips for the whole width, each as
// high as the line is at its middle.
inline void DrawSpeedFill(ui::CDrawList& d, const std::vector<SPoint>& pts, const STimelineMap& m, float y_base, unsigned dim_from, ui::Color color)
{
	const size_t n = pts.size();
	if (n < 1) return;
	const float width = m.x1 - m.x0;
	float step = ceilf(width / (float)kTimelineMaxFillStrips);
	if (step < 1.f) step = 1.f;
	size_t j = 0;
	for (float xs = m.x0; xs < m.x1; xs += step)
	{
		const float w = xs + step > m.x1 ? m.x1 - xs : step, xc = xs + w * 0.5f;
		if (xc < pts[0].x || xc > pts[n - 1].x) continue;
		while (j + 1 < n && pts[j + 1].x < xc) ++j;
		float y = pts[j].y;
		if (j + 1 < n)
		{
			const float dx = pts[j + 1].x - pts[j].x;
			float t = dx > 0.f ? (xc - pts[j].x) / dx : 0.f;
			if (t < 0.f) t = 0.f;
			if (t > 1.f) t = 1.f;
			y = pts[j].y + (pts[j + 1].y - pts[j].y) * t;
		}
		const float top = floorf(y);
		const bool dim = XToTick(m, xc) >= (float)dim_from;
		d.Rect(ui::MakeRect(xs, top, w, y_base - top), dim ? ui::WithAlpha(color, kTimelineDimAlpha) : color);
	}
}

// Runs of pixel columns: an interval [a, b) of whole pixels joins the last run when it overlaps it
// (touching = adjacent columns too when touch is TRUE), so that what falls into one column is drawn
// once. runs holds pairs of x0 and x1.
inline void AddColumns(std::vector<float>& runs, float a, float b, bool touch)
{
	if (b < a + 1.f) b = a + 1.f;
	const size_t n = runs.size();
	if (n >= 2 && (touch ? a <= runs[n - 1] : a < runs[n - 1])) { if (b > runs[n - 1]) runs[n - 1] = b; return; }
	runs.push_back(a); runs.push_back(b);
}

// ---------------------------------------------------------------------------------------------
// Lanes
// ---------------------------------------------------------------------------------------------
// The strafebot is the state the script runs with: what no token decides is the model's ambient state
// (ambient: -1 unknown, else on + 2 * side), as JumpRunState takes it; bot_ambient says whether the bot
// runs by the ambient state.
inline void LaneValues(const SNodeState& s, int ambient, unsigned& keys, unsigned& jump, unsigned& bot, bool& bot_ambient)
{
	keys = 0;
	if (s.holds & (1u << (tasg::opHoldForward - 1))) keys |= 1u;
	if (s.holds & (1u << (tasg::opHoldMoveLeft - 1))) keys |= 2u;
	if (s.holds & (1u << (tasg::opHoldBack - 1))) keys |= 4u;
	if (s.holds & (1u << (tasg::opHoldMoveRight - 1))) keys |= 8u;
	jump = (s.holds & (1u << (tasg::opHoldJump - 1))) ? 1u : 0u;
	bot_ambient = s.strafebot < 0;
	const bool on = bot_ambient ? ambient >= 0 && (ambient & 1) != 0 : s.strafebot == 1;
	const int side = s.strafebot_side >= 0 ? s.strafebot_side : ambient >= 0 ? ambient >> 1 : 0;
	bot = on ? (side == 1 ? 2u : side == 2 ? 3u : 1u) : 0u;
}

// The state after a node's items holds from the tick on which the node's wait resolved to the tick
// of the next node (or the end of the path, when the next one is never reached). The throws lane is
// not the document's: ThrowSpans fills it from the model.
inline void BuildLanes(const IEditorModel& model, const std::vector<SNode>& nodes, const std::vector<SNodeState>& states, std::vector<STimelineSpan> out[eLaneCount])
{
	for (int lane = 0; lane < eLaneCount; ++lane) out[lane].clear();
	const size_t total = model.SampleCount();
	const size_t n = nodes.size() < states.size() ? nodes.size() : states.size();
	std::vector<int> ticks(n, -1);
	for (size_t i = 0; i < n; ++i) ticks[i] = i == 0 ? 0 : nodes[i].wait_item >= 0 ? model.TokenTick(nodes[i].wait_item) : -1;
	for (size_t i = 0; i < n; ++i)
	{
		if (ticks[i] < 0 || (size_t)ticks[i] >= total) continue;
		const unsigned from = (unsigned)ticks[i];
		unsigned to = (unsigned)total;
		if (i + 1 < n && ticks[i + 1] >= 0 && (size_t)ticks[i + 1] < total) to = (unsigned)ticks[i + 1];
		if (to <= from) continue;
		unsigned value[eLaneCount];
		bool bot_ambient = false;
		LaneValues(states[i], model.AmbientStrafebot(), value[eLaneKeys], value[eLaneJump], value[eLaneStrafebot], bot_ambient);
		value[eLaneThrows] = 0;
		for (int lane = 0; lane < eLaneCount; ++lane)
		{
			if (!value[lane]) continue;
			const bool ambient = lane == eLaneStrafebot && bot_ambient;
			std::vector<STimelineSpan>& spans = out[lane];
			if (!spans.empty() && spans.back().value == value[lane] && spans.back().ambient == ambient && spans.back().to == from) spans.back().to = to;
			else { STimelineSpan s = { from, to, value[lane], ambient }; spans.push_back(s); }
		}
	}
}

// The throws lane (design 2026-11-27-tas-fire-zoom-prediction, 5.4): one span per throw of the model,
// from its sample index to its flight's end inclusive, value its position in ThrowAt plus 1; kinds gets
// each span's SThrow::kind (its colour). scratch keeps its memory from frame to frame: a throw's flight
// is copied by ThrowAt, and a steady frame allocates nothing for it.
inline void ThrowSpans(const IEditorModel& model, SThrowView& scratch, std::vector<STimelineSpan>& out, std::vector<unsigned>* kinds = 0)
{
	out.clear();
	if (kinds) kinds->clear();
	const size_t n = model.ThrowCount();
	for (size_t i = 0; i < n; ++i)
	{
		if (!model.ThrowAt(i, scratch)) continue;
		const unsigned from = scratch.t.index, end = scratch.f.end_index > from ? scratch.f.end_index : from;
		STimelineSpan span = { from, end + 1, (unsigned)i + 1, false };
		out.push_back(span);
		if (kinds) kinds->push_back(scratch.t.kind);
	}
}

inline ui::Color ThrowColor(unsigned kind) { return kind == kThrowGrenade ? ui::kWorldGrenade : ui::kWorldBolt; }

inline bool DraggableNode(const IEditorModel& model, const std::vector<SNode>& nodes, int node, bool is_jump)
{
	if (is_jump || node <= 0 || node >= (int)nodes.size()) return false;
	if (model.Document().read_only) return false;          // no ring where nothing would land: a press is a click
	const int wait = nodes[node].wait_item;
	if (wait < 0 || wait >= (int)model.Document().items.size()) return false;
	const int opcode = model.Document().items[wait].info.opcode;
	return opcode == tasg::opWaitPH || opcode == tasg::opWaitMS;
}

inline bool Selected(const SViewState& view, int node)
{
	for (size_t i = 0; i < view.selected_nodes.size(); ++i) if (view.selected_nodes[i] == node) return true;
	return false;
}

inline const char* HorizonText(EHorizon h)
{
	switch (h)
	{
	case eHorizonEnd: return "End of the script";
	case eHorizonStall: return "The script stalls here";
	case eHorizonItem: return "The prediction stops at an item";
	case eHorizonDeath: return "The actor dies here";
	case eHorizonLimit: return "Tick limit of the prediction";
	default: return "";
	}
}

inline ui::Color HorizonColor(EHorizon h)
{
	return h == eHorizonDeath ? ui::kError : h == eHorizonEnd ? ui::kTextDim : ui::kWarning;
}

inline void FormatSeconds(double seconds, int decimals, bool unit, std::string& out)
{
	char buffer[48];
	if (seconds < 0.0005 && seconds > -0.0005) seconds = 0.0;          // no "-0.0"
	snprintf(buffer, sizeof(buffer), unit ? "%.*f s" : "%.*f", decimals, seconds);
	out = buffer;
}

inline void LaneTip(ETimelineLane lane, const STimelineSpan& s, std::string& out)
{
	char ticks[64];
	snprintf(ticks, sizeof(ticks), ", tick %u to %u", s.from, s.to);
	std::string text;
	TimelineSpanText(lane, s.value, text);
	if (lane == eLaneKeys) out = text + " held";
	else if (lane == eLaneJump) out = "jump held";
	else out = std::string("strafebot ") + (s.value == 2 ? "left" : s.value == 3 ? "right" : "auto") + (s.ambient ? " (ambient)" : "");
	out += ticks;
}

// What the panel computes from the document and the path, kept until they or the view change: a
// second frame with nothing new reads no sample.
struct SCache
{
	const IEditorModel* model; unsigned generation;
	bool doc_valid; unsigned doc_revision, doc_path_revision; size_t doc_count; int doc_ambient;
	std::vector<SNode> nodes; std::vector<SNodeState> states; std::vector<STimelineSpan> lanes[eLaneCount];
	SThrowView throw_scratch; std::vector<unsigned> throw_kinds;      // the throws lane, made again every frame (ThrowSpans)
	bool path_valid; unsigned path_revision; size_t count, live_count;
	float top;
	bool view_valid; size_t sim_to; float first, visible, x0, x1, y_base, y_height, bucket, notice_gap;
	std::vector<SPoint> predicted, live;
	std::vector<float> air;            // pairs of x0, x1: merged air runs
	std::vector<float> notices;        // x of the notice marks drawn
	std::vector<int> notice_marks;     // per x of notices: its mark in marks
	std::vector<SNoticeMark> marks;    // the path's notice marks (NoticeMarksAdd), per path revision
	std::vector<std::string> mark_tips;   // per mark: its reason in words (code page 1251), the tooltip
};

inline SCache& Cache()
{
	static SCache cache;               // static storage is zeroed: nothing is valid
	return cache;
}

// The pips that are drawn: a row or a cluster of rows closer than kTimelineClusterPx.
struct SPip { size_t first, last; float x0, x1; };       // indices into the sorted order; the first and last pip's x

}   // namespace timeline_panel_detail

STimelineMap TimelineMapOf(const ui::SRect& r, float scale, const SViewState& view)
{
	const float pad = ui::Snap(ui::kTimelinePadX * scale);
	STimelineMap m = { r.x0 + pad, r.x1 - pad, view.timeline_first_tick, view.timeline_ticks_visible };
	return m;
}

void TimelineLaneRects(const ui::SRect& r, float scale, const SViewState& view, ui::SRect out[eLaneCount])
{
	using namespace ui;
	const STimelineMap map = TimelineMapOf(r, scale, view);
	const float tall_h = Snap(kTimelineLaneTallH * scale), thin_h = Snap(kTimelineLaneH * scale) < 1.f ? 1.f : Snap(kTimelineLaneH * scale), gap = Snap(kTimelineLaneGap * scale);
	const float w = map.x1 - map.x0, bottom = r.y1 - Snap(kTimelineLaneBottom * scale);
	out[eLaneThrows] = MakeRect(map.x0, bottom - thin_h, w, thin_h);
	out[eLaneStrafebot] = MakeRect(map.x0, out[eLaneThrows].y0 - gap - tall_h, w, tall_h);
	out[eLaneJump] = MakeRect(map.x0, out[eLaneStrafebot].y0 - gap - thin_h, w, thin_h);
	out[eLaneKeys] = MakeRect(map.x0, out[eLaneJump].y0 - gap - tall_h, w, tall_h);
}

ui::SRect TimelineLeadRect(const ui::SRect& r, float scale, const SViewState& view)
{
	using namespace ui;
	SRect lanes[eLaneCount];
	TimelineLaneRects(r, scale, view, lanes);
	const float h = Snap(kStatsLeadH * scale);
	return MakeRect(lanes[eLaneKeys].x0, lanes[eLaneKeys].y0 - Snap(kStatsLeadGap * scale) - h, Width(lanes[eLaneKeys]), h);
}

void TimelineThrowText(const SThrowView& v, std::string& out)
{
	char text[192];
	const SThrow& t = v.t;
	// A flight the run's end cut is still under way there: no end tick is named (design
	// 2026-11-27-tas-physics-prediction, 6.2).
	if (t.kind == kThrowGrenade && v.f.cut)
	{
		const char* section = t.section[0] ? t.section : "grenade";
		snprintf(text, sizeof(text), "%.31s thrown at tick %u (force %.1f) \xC2\xB7 in flight at the prediction's end \xC2\xB7 fuse %.1f s", section, t.index, t.force, t.fuse_ms / 1000.0);
	}
	// An uncertain fuse (design 2026-12-08-tas-grenade-prediction, N4, N5): live can explode a few ticks earlier or later.
	else if (t.kind == kThrowGrenade && v.f.fuse_uncertain)
	{
		const char* section = t.section[0] ? t.section : "grenade";
		snprintf(text, sizeof(text), "%.31s thrown at tick %u (force %.1f) \xC2\xB7 explodes at about tick %u (fuse uncertain) \xC2\xB7 fuse %.1f s", section, t.index, t.force, v.f.end_index, t.fuse_ms / 1000.0);
	}
	else if (t.kind == kThrowGrenade)
	{
		const char* section = t.section[0] ? t.section : "grenade";
		snprintf(text, sizeof(text), "%.31s thrown at tick %u (force %.1f) \xC2\xB7 explodes at tick %u \xC2\xB7 fuse %.1f s", section, t.index, t.force, v.f.end_index, t.fuse_ms / 1000.0);
	}
	else if (v.f.cut) snprintf(text, sizeof(text), "bolt thrown at tick %u \xC2\xB7 in flight at the prediction's end", t.index);
	// A bolt that never comes to rest is removed by the game when its lifetime ends: the text says so
	// rather than naming a landing that does not happen. It does not say where the bolt is then, because
	// one still sliding on a steep slope or too fast to rest ends unrested while it touches the surface.
	else if (v.f.rests) snprintf(text, sizeof(text), "bolt thrown at tick %u \xC2\xB7 lands at tick %u", t.index, v.f.end_index);
	else snprintf(text, sizeof(text), "bolt thrown at tick %u \xC2\xB7 removed at tick %u (lifetime)", t.index, v.f.end_index);
	out = text;
}

void TimelineSpanText(ETimelineLane lane, unsigned value, std::string& out)
{
	out.clear();
	if (lane == eLaneKeys)
	{
		static const char* const letters[4] = { "W", "A", "S", "D" };
		for (int k = 0; k < 4; ++k)
			if (value & (1u << k)) { if (!out.empty()) out += " "; out += letters[k]; }
	}
	else if (lane == eLaneStrafebot) out = value == 2 ? "L" : value == 3 ? "R" : value == 1 ? "A" : "";
}

void TimelineLaneSpans(const IEditorModel& model, ETimelineLane lane, std::vector<STimelineSpan>& out)
{
	out.clear();
	if (lane < 0 || lane >= eLaneCount) return;
	if (lane == eLaneThrows) { SThrowView scratch; timeline_panel_detail::ThrowSpans(model, scratch, out); return; }
	std::vector<SNode> nodes;
	std::vector<SNodeState> states;
	BuildNodes(model.Document(), nodes);
	DeriveStates(model.Document(), nodes, states);
	std::vector<STimelineSpan> all[eLaneCount];
	timeline_panel_detail::BuildLanes(model, nodes, states, all);
	out = all[lane];
}

void TimelinePanel(SFrameContext& f, const ui::SRect& r, STimelineResult& out)
{
	using namespace ui;
	using namespace timeline_panel_detail;
	memset(&out, 0, sizeof(out));
	out.pip_clicked = -1; out.pip_node = -1; out.hover_tick = -1; out.place_tick = -1; out.seek_place_tick = -1; out.work_end = UINT_MAX;
	CContext& c = *f.c;
	CDrawList& d = c.Draw();
	SPanelState& st = PanelState();
	SViewState& view = *f.view;
	const IEditorModel& model = *f.model;
	const SInput& in = c.Input();
	if (Width(r) <= 0 || Height(r) <= 0) return;
	Panel(c, r);

	const size_t count = model.SampleCount();
	SStatusView status;
	model.Status(status);
	// The view's extent: the longest path the panel has shown in this session, not the samples of this
	// frame. A re-simulation cuts the path at the changed tick before it runs, and a text that goes by
	// reload empties it: the view the user set stays through that. The extent comes down to the path
	// only when a prediction ran to the script's end (a shorter script). Behind a work range's end that
	// stops the path there is as much room again as the path up to it, so that the end can be moved
	// to a later tick.
	if (status.horizon == eHorizonEnd && status.status != eStatusSimulating) st.tl_extent = (float)count;
	else if ((float)count > st.tl_extent) st.tl_extent = (float)count;
	float total = st.tl_extent;
	if (model.WorkEnd() != UINT_MAX && status.horizon == eHorizonLimit && ((float)model.WorkEnd() + 1.f) * 2.f > total) total = ((float)model.WorkEnd() + 1.f) * 2.f;
	const float pad = c.Px(kTimelinePadX);
	if (Width(r) - pad * 2 < 1.f) return;

	// The view: kept on the path, zoomed by the wheel around the pointer, panned by the middle button.
	if (!(view.timeline_ticks_visible >= kTimelineMinVisibleTicks)) view.timeline_ticks_visible = kTimelineDefaultTicks;
	if (!(view.timeline_first_tick >= 0.f)) view.timeline_first_tick = 0.f;
	Pan(view.timeline_first_tick, view.timeline_ticks_visible, 0.f, total);
	STimelineMap map = TimelineMapOf(r, c.Scale(), view);
	SToolkitState& kit = c.Toolkit();
	const bool pointer_in = c.PointerIn(r);
	if (in.wheel != 0 && pointer_in && !kit.wheel_used)
	{
		ZoomAround(view.timeline_first_tick, view.timeline_ticks_visible, XToTick(map, in.mouse_x), powf(kTimelineZoomStep, in.wheel), total);
		kit.wheel_used = true;
		map.first_tick = view.timeline_first_tick; map.ticks_visible = view.timeline_ticks_visible;
	}
	if (in.mouse_valid && in.pressed[2] && in.down[2] && pointer_in) { st.tl_pan = true; st.tl_pan_x = in.mouse_x; }
	else if (st.tl_pan)
	{
		if (in.down[2] && in.mouse_valid)
		{
			const float dx = in.mouse_x - st.tl_pan_x;
			Pan(view.timeline_first_tick, view.timeline_ticks_visible, -dx * map.ticks_visible / (map.x1 - map.x0), total);
			st.tl_pan_x = in.mouse_x;
			map.first_tick = view.timeline_first_tick;
		}
		else if (!in.down[2]) st.tl_pan = false;
	}
	// The playhead stays in sight: when it has moved since the last frame (Home, End, a node jump, a
	// seek from the console, play, the end of play) the view scrolls to it, except while the user
	// drags or pans the timeline itself (a scrub, a pip, the work end's flag, the middle button).
	{
		const unsigned playhead_now = (unsigned)model.Playhead();
		const bool user_moves = st.tl_pan || st.tl_scrub || st.tl_pip_down || st.tl_flag_down || (in.down[0] && pointer_in);
		if (count > 0 && st.tl_seen && playhead_now != st.tl_seen_playhead && !user_moves)
		{
			KeepInSight(view.timeline_first_tick, view.timeline_ticks_visible, (float)playhead_now, total);
			map.first_tick = view.timeline_first_tick;
		}
		st.tl_seen = true; st.tl_seen_playhead = playhead_now;
	}
	const float ticks_per_pixel = map.ticks_visible / (map.x1 - map.x0);

	// Where things are, from the top of the panel. The lanes from the bottom: throws, strafebot, jump,
	// keys (TimelineLaneRects; the lead lane above them takes its place from the same helper).
	const float ruler_h = c.Px(kTimelineRulerH), body_top = r.y0 + c.Px(kTimelineBodyTop), pip_y = r.y0 + c.Px(kTimelinePipY);
	SRect lane_rect[eLaneCount];
	TimelineLaneRects(r, c.Scale(), view, lane_rect);
	const float lanes_top = lane_rect[eLaneKeys].y0;
	// While a comparison is shown, the lead lane takes the lower part of the speed graph's room.
	const bool lead_shown = ComparisonShown() && !st.cmp_lead.empty();
	const SRect lead_rect = TimelineLeadRect(r, c.Scale(), view);
	const float y_base = (lead_shown ? lead_rect.y0 : lanes_top) - c.Px(kTimelineGraphGap), graph_top = r.y0 + c.Px(kTimelineGraphTop);
	const float grid_top = r.y0 + ruler_h;
	const float line_w = c.Px(kTimelineGridLine) < 1.f ? 1.f : c.Px(kTimelineGridLine);

	// What the model says, and what is computed from it: kept while nothing changes.
	SInfoView info;
	model.Info(info);
	const double tick_seconds = info.tick_seconds > 0.f ? (double)info.tick_seconds : (double)kTimelineFallbackTickSeconds;
	const unsigned sim_to = (unsigned)model.SimulatedTo();
	SCache& cache = Cache();
	if (cache.model != &model || cache.generation != st.tl_generation)
	{
		cache.model = &model; cache.generation = st.tl_generation;
		cache.doc_valid = cache.path_valid = cache.view_valid = false;
	}
	if (!cache.doc_valid || cache.doc_revision != model.DocumentRevision() || cache.doc_path_revision != model.PathRevision() || cache.doc_count != count || cache.doc_ambient != model.AmbientStrafebot())
	{
		cache.doc_valid = true; cache.doc_revision = model.DocumentRevision(); cache.doc_path_revision = model.PathRevision(); cache.doc_count = count; cache.doc_ambient = model.AmbientStrafebot();
		BuildNodes(model.Document(), cache.nodes);
		DeriveStates(model.Document(), cache.nodes, cache.states);
		BuildLanes(model, cache.nodes, cache.states, cache.lanes);
	}
	// The throws lane is the model's (its flights are computed per throw record, not per path revision):
	// read every frame, a few spans.
	ThrowSpans(model, cache.throw_scratch, cache.lanes[eLaneThrows], &cache.throw_kinds);
	if (!cache.path_valid || cache.path_revision != model.PathRevision() || cache.count != count || cache.live_count != model.LiveSampleCount())
	{
		cache.path_valid = true; cache.path_revision = model.PathRevision(); cache.count = count; cache.live_count = model.LiveSampleCount();
		cache.top = TopSpeed(model);
		cache.view_valid = false;
		// The notice marks (spec W6): where a notice appears, with its reason as the tooltip.
		SNoticeScan scan;
		NoticeMarksBegin(scan, cache.marks);
		for (size_t i = 0; i < count; ++i) { const SSample& sm = model.Sample(i); if (sm.notices) NoticeMarksAdd(scan, (unsigned)i, sm.notices, cache.marks, sm.item, (sm.notices & (kNoticeNotPredicted | kNoticeZoneStrike | kNoticeBlast | kNoticeBlastHit)) ? model.MovedObjectName((unsigned)i).c_str() : 0); }
		cache.mark_tips.resize(cache.marks.size());
		for (size_t k = 0; k < cache.marks.size(); ++k)
		{
			const SNoticeMark& mk = cache.marks[k];
			// The moved bit names its object (design 2026-11-27-tas-physics-prediction, 6.3).
			const std::string moved = (mk.bits & kNoticesNamed) ? model.MovedObjectName(mk.tick) : std::string();
			Utf8ToCp1251((mk.unvouching ? "Notice: " : "Point notice: ") + NoticeReasonItem(mk.bits, mk.tick, 0, mk.item, moved.empty() ? 0 : moved.c_str()), cache.mark_tips[k]);
		}
	}
	float bucket = ceilf((map.x1 - map.x0) * (float)kTimelinePointsPerBucket / (float)kTimelineMaxLinePoints);
	if (bucket < 1.f) bucket = 1.f;
	const float notice_gap = c.Px(kTimelineNoticeGap);
	if (!cache.view_valid || cache.sim_to != sim_to || cache.first != map.first_tick || cache.visible != map.ticks_visible || cache.x0 != map.x0 || cache.x1 != map.x1
	    || cache.y_base != y_base || cache.y_height != y_base - graph_top || cache.bucket != bucket || cache.notice_gap != notice_gap)
	{
		cache.view_valid = true; cache.sim_to = sim_to; cache.first = map.first_tick; cache.visible = map.ticks_visible; cache.x0 = map.x0; cache.x1 = map.x1;
		cache.y_base = y_base; cache.y_height = y_base - graph_top; cache.bucket = bucket; cache.notice_gap = notice_gap;
		SpeedPoints(model, false, map, y_base, y_base - graph_top, cache.top, bucket, cache.predicted);
		SpeedPoints(model, true, map, y_base, y_base - graph_top, cache.top, bucket, cache.live);
		cache.air.clear(); cache.notices.clear(); cache.notice_marks.clear();
		size_t lo = 0, hi = 0;
		if (VisibleRange(map, count, lo, hi))
		{
			const float left = floorf(map.x0), right = ceilf(map.x1);
			for (size_t i = lo; i <= hi; ++i)
			{
				const SSample& s = model.Sample(i);
				if (s.airborne)
				{
					float a = floorf(TickToX(map, (float)i)), b = ceilf(TickToX(map, (float)(i + 1)));
					if (a < left) a = left;
					if (b > right) b = right;
					if (b > a) AddColumns(cache.air, a, b, true);
				}
			}
			// At most one mark in a few pixels; an unvouching mark takes the place of a point mark there.
			float last_notice = -1e9f;
			for (size_t k = 0; k < cache.marks.size(); ++k)
			{
				const SNoticeMark& mk = cache.marks[k];
				if (mk.tick < lo || mk.tick > hi) continue;
				const float x = floorf(TickToX(map, (float)mk.tick));
				if (x < map.x0 || x > map.x1) continue;
				if (x - last_notice >= notice_gap) { cache.notices.push_back(x); cache.notice_marks.push_back((int)k); last_notice = x; }
				else if (mk.unvouching && !cache.marks[cache.notice_marks.back()].unvouching) cache.notice_marks.back() = (int)k;
			}
		}
	}
	const std::vector<SNode>& doc_nodes = cache.nodes;
	const std::vector<STimelineSpan>* lanes = cache.lanes;
	const std::vector<SNodeView> none;
	const std::vector<SNodeView>& rows = f.nodes ? *f.nodes : none;

	c.PushId("timeline");
	d.PushClip(r);

	// The body takes the pointer first; what is drawn and asked for later wins where they overlap.
	const Id body_id = c.MakeId("body");
	bool body_hovered = false, body_held = false;
	const bool body_clicked = c.Behave(body_id, r, body_hovered, body_held);
	const bool was_scrubbing = st.tl_scrub;
	if (body_held && count > 0)
	{
		st.tl_scrub = true;
		if (in.mouse_valid) st.tl_scrub_tick = SnapTick(XToTick(map, in.mouse_x), count);
		out.scrubbing = true; out.scrub_tick = st.tl_scrub_tick;
	}
	else if (was_scrubbing)
	{
		if (in.released[0] && count > 0) { out.seek = true; out.seek_tick = in.mouse_valid ? SnapTick(XToTick(map, in.mouse_x), count) : st.tl_scrub_tick; if (in.mouse_valid) out.seek_place_tick = PlaceTickAt(XToTick(map, in.mouse_x)); }
		st.tl_scrub = false;
	}
	else if (body_clicked && count > 0) { out.seek = true; out.seek_tick = SnapTick(XToTick(map, c.PressX()), count); out.seek_place_tick = PlaceTickAt(XToTick(map, c.PressX())); }
	if (pointer_in && count > 0 && in.mouse_valid) { out.hover_tick = (int)SnapTick(XToTick(map, in.mouse_x), count); out.place_tick = PlaceTickAt(XToTick(map, in.mouse_x)); }

	// What the ruler's labels must keep clear of: the playhead's bubble and the work end's flag.
	const unsigned playhead = out.scrubbing ? out.scrub_tick : (unsigned)model.Playhead();
	const float playhead_x = count > 0 ? TickToX(map, (float)playhead) : -1e9f, playhead_half = (c.Px(kTimelinePlayheadW) < 1.f ? 1.f : c.Px(kTimelinePlayheadW)) * 0.5f;
	std::string bubble_text;
	FormatSeconds((double)playhead * tick_seconds, kTimelineBubbleDecimals, false, bubble_text);
	const float small_h = d.LineHeight(eFontSmall);
	const float bubble_w = Snap(d.TextWidth(eFontSmall, bubble_text.c_str()) + c.Px(kTimelineBubblePadX) * 2);
	const float bubble_h = c.Px(kTimelineBubbleH) > small_h ? c.Px(kTimelineBubbleH) : Snap(small_h);
	float bubble_x = Snap(TickToX(map, (float)playhead) - bubble_w * 0.5f);
	if (bubble_x + bubble_w > r.x1 - 1) bubble_x = r.x1 - 1 - bubble_w;
	if (bubble_x < r.x0 + 1) bubble_x = r.x0 + 1;
	float bubble_y = r.y0 + c.Px(kTimelineBubbleY);
	if (bubble_y + bubble_h > r.y0 + ruler_h) bubble_y = r.y0 + ruler_h - bubble_h;
	if (bubble_y < r.y0) bubble_y = r.y0;
	const SRect bubble = MakeRect(bubble_x, bubble_y, bubble_w, bubble_h);
	const unsigned work_end = model.WorkEnd();
	const float fw = c.Px(kTimelineFlagW), fh = c.Px(kTimelineFlagH);
	const SRect flag = MakeRect(floorf(TickToX(map, (float)work_end)), r.y0 + 1, fw, fh);
	const bool flag_shown = work_end != UINT_MAX && count > 0;

	// Ruler and grid.
	{
		const double seconds_visible = (double)map.ticks_visible * tick_seconds;
		const float step = RulerStepSeconds((float)seconds_visible, map.x1 - map.x0);
		const int decimals = step >= 1.f ? 0 : step >= 0.1f ? 1 : 2;
		const double first_s = (double)map.first_tick * tick_seconds, last_s = first_s + seconds_visible;
		const float label_top = r.y0 + floorf((ruler_h - small_h) * 0.5f);
		bool first_label = true;
		int labels = 0;
		std::string text;
		for (double k = ceil(first_s / step - 1e-6); k * step <= last_s + 1e-9 && labels < kTimelineMaxLabels; k += 1, ++labels)
		{
			const float x = TickToX(map, (float)(k * step / tick_seconds));
			if (x < map.x0 - 0.5f) continue;
			if (x > map.x1 + 0.5f) break;
			d.Rect(MakeRect(floorf(x), grid_top, line_w, r.y1 - grid_top), kTimelineGrid);
			FormatSeconds(k * step, decimals, first_label, text);
			const float label_x = floorf(x) + c.Px(kTimelineLabelDx), label_w = d.TextWidth(eFontSmall, text.c_str()), keep = c.Px(kTimelineLabelDx);
			const SRect label = MakeRect(label_x - keep, label_top, label_w + keep * 2, small_h);
			bool covered = label.x0 < bubble.x1 && bubble.x0 < label.x1 && label.y0 < bubble.y1 && bubble.y0 < label.y1;
			if (flag_shown && label.x0 < flag.x1 && flag.x0 < label.x1 && label.y0 < flag.y1 && flag.y0 < label.y1) covered = true;
			if (label_x + label_w > r.x1 - 1) covered = true;                    // it would run out of the panel
			if (!covered) { d.Text(eFontSmall, label_x, label_top, kTextDim, text.c_str()); first_label = false; }
		}
	}

	// Air spans: where the actor is not on the ground, one rectangle per run of pixel columns.
	for (size_t k = 0; k + 1 < cache.air.size(); k += 2) d.Rect(MakeRect(cache.air[k], body_top, cache.air[k + 1] - cache.air[k], r.y1 - body_top), kTimelineAir);

	// The pointer's tick, faintly.
	if (out.hover_tick >= 0 && !out.scrubbing) d.Rect(MakeRect(floorf(TickToX(map, (float)out.hover_tick)), grid_top, line_w, r.y1 - grid_top), WithAlpha(kText, kTimelineHoverAlpha));

	// The speed graph of the predicted path, and the live path's line.
	if (count > 0 && y_base - graph_top > 2.f)
	{
		std::vector<float> xy;
		d.PushClip(MakeRect(map.x0, r.y0, map.x1 - map.x0, Height(r)));
		DrawSpeedFill(d, cache.predicted, map, y_base, sim_to, WithAlpha(kSpeedSlow, kTimelineGraphFill));
		DrawSpeedLineRamp(d, cache.predicted, sim_to, c.Px(kTimelineGraphLine) < 1.f ? 1.f : c.Px(kTimelineGraphLine), c.Px(kTimelineRampPx), xy);
		if (model.LiveSampleCount() > 0) DrawSpeedLine(d, cache.live, UINT_MAX, c.Px(kTimelineLiveLine) < 1.f ? 1.f : c.Px(kTimelineLiveLine), kVerified, xy);
		d.PopClip();
	}

	// The lead over the compared path (spec 13 Compare): a zero line, columns up while this path is
	// ahead and down while it is behind, scaled to the largest lead in view.
	if (lead_shown && Height(lead_rect) >= 2.f)
	{
		const std::vector<float>& lead = st.cmp_lead;
		const float columns_w = map.x1 - map.x0;
		float step = ceilf(columns_w / (float)kTimelineMaxLinePoints);
		if (step < 1.f) step = 1.f;
		const int columns = (int)(columns_w / step);
		std::vector<float> lo(columns > 0 ? columns : 0, 0.f), hi(columns > 0 ? columns : 0, 0.f);
		float range = kStatsLeadMinSeconds;
		for (int k = 0; k < columns; ++k)
		{
			const float t0 = XToTick(map, map.x0 + step * k), t1 = XToTick(map, map.x0 + step * (k + 1));
			if (t1 < 0.f || t0 >= (float)lead.size()) continue;
			size_t a = t0 < 0.f ? 0 : (size_t)t0, b = t1 < 0.f ? 0 : (size_t)ceilf(t1);
			if (b >= lead.size()) b = lead.size() - 1;
			const size_t stride = (b - a) / kStatsLeadColumns + 1;
			for (size_t i = a; i <= b; i += stride)
			{
				const float v = lead[i];
				if (v != v) continue;
				if (v < lo[k]) lo[k] = v;
				if (v > hi[k]) hi[k] = v;
			}
			if (-lo[k] > range) range = -lo[k];
			if (hi[k] > range) range = hi[k];
		}
		const float mid = Snap((lead_rect.y0 + lead_rect.y1) * 0.5f), half = mid - lead_rect.y0 < lead_rect.y1 - mid ? mid - lead_rect.y0 : lead_rect.y1 - mid;
		d.Rect(MakeRect(lead_rect.x0, mid, Width(lead_rect), 1.f), WithAlpha(kText, kStatsLeadZeroAlpha));
		for (int k = 0; k < columns; ++k)
		{
			const float x0 = Snap(map.x0 + step * k), x1 = Snap(map.x0 + step * (k + 1));
			if (x1 <= x0) continue;
			const float up = Snap(hi[k] / range * half), down = Snap(-lo[k] / range * half);
			if (up >= 1.f) d.Rect(MakeRect(x0, mid - up, x1 - x0, up), WithAlpha(kStatsAhead, kStatsLeadAlpha));
			if (down >= 1.f) d.Rect(MakeRect(x0, mid + 1.f, x1 - x0, down - 1.f > 0.f ? down - 1.f : 1.f), WithAlpha(kStatsBehind, kStatsLeadAlpha));
		}
		if (in.mouse_valid && pointer_in && Contains(lead_rect, in.mouse_x, in.mouse_y))
		{
			const float t = floorf(XToTick(map, in.mouse_x) + 0.5f);          // the nearest tick, as the hover line and the seek take it
			if (t >= 0.f && t < (float)lead.size() && lead[(size_t)t] == lead[(size_t)t])
			{
				const float v = lead[(size_t)t];
				char tip[96];
				if (fabsf(v) < 0.005f) snprintf(tip, sizeof(tip), "Even at tick %u", (unsigned)t);
				else snprintf(tip, sizeof(tip), "%s by %.2f s at tick %u", v > 0.f ? "Ahead" : "Behind", fabsf(v), (unsigned)t);
				c.RequestTooltip(tip);
			}
			else if (t >= (float)lead.size() && !st.cmp_lead_valid)      // the lead job has not reached this tick yet
			{
				char tip[96];
				snprintf(tip, sizeof(tip), "Lead at tick %u: updating", (unsigned)t);
				c.RequestTooltip(tip);
			}
		}
	}

	// The simulation's front while it runs: a gradient of one-pixel columns that ends at the last
	// simulated tick.
	if (status.status == eStatusSimulating && count > 0)
	{
		const float x = floorf(TickToX(map, (float)sim_to));
		const float w = c.Px(kTimelineFrontW);
		if (x >= map.x0 && x <= map.x1 + w && w >= 1.f)
		{
			const int columns = (int)w;
			for (int i = 0; i < columns; ++i)
			{
				const float x0 = x - (float)(columns - i);
				if (x0 + 1.f <= map.x0 || x0 >= map.x1) continue;
				d.Rect(MakeRect(x0, grid_top, 1.f, r.y1 - grid_top), WithAlpha(kAccent, kTimelineFrontAlpha * (float)(i + 1) / (float)columns));
			}
			d.Rect(MakeRect(x, grid_top, line_w, r.y1 - grid_top), WithAlpha(kAccent, kTimelineFrontLineAlpha));
		}
	}

	// Lanes with their letters inside: one rectangle per run of touching pixel columns (every value of
	// a lane has the same fill, so runs that touch are one rectangle and a lane costs at most one
	// rectangle per two columns), the letters of a segment that is wide enough for them. The tall lanes
	// (keys, strafebot) are tinted bands behind the playhead and the pips; the jump lane stays strong,
	// and a jump-lane run is at least kTimelineLaneMinMarkW wide and centred on its ticks, so that a
	// hold of a tick or two can be seen at real-time pace. The throws lane is as thin and as strong, one
	// rectangle per throw in its kind's colour (two kinds, and spans that may overlap: no runs).
	{
		static const Color colors[eLaneCount] = { kCatKeys, kCatMacro, kWorldBot, kWorldGrenade };
		const float mark_w = c.Px(kTimelineLaneMinMarkW);
		std::vector<float> runs;
		std::vector<size_t> lettered;
		const float pad_text = c.Px(kTimelineLetterPad);
		std::string text;
		for (int lane = 0; lane < eLaneCount; ++lane)
		{
			const SRect& lr = lane_rect[lane];
			if (lane == eLaneThrows)
			{
				const std::vector<STimelineSpan>& spans = lanes[lane];
				int hovered = -1;
				for (size_t k = 0; k < spans.size(); ++k)
				{
					const STimelineSpan& s = spans[k];
					const float xs = TickToX(map, (float)s.from), xe = TickToX(map, (float)s.to);
					if (xe < map.x0 || xs > map.x1) continue;
					const float xa = xs < map.x0 ? map.x0 : xs, xb = xe > map.x1 ? map.x1 : xe;
					float a = floorf(xa), b = ceilf(xb);
					if (b - a < mark_w) { a = floorf((xa + xb) * 0.5f - mark_w * 0.5f); b = a + mark_w; }   // centred on the flight
					const unsigned kind = k < cache.throw_kinds.size() ? cache.throw_kinds[k] : kThrowBolt;
					d.Rect(MakeRect(a, lr.y0, b - a, Height(lr)), WithAlpha(ThrowColor(kind), kTimelineLaneAlpha));
					// The last one under the pointer (drawn over the others) gives the tooltip.
					if (in.mouse_valid && pointer_in && in.mouse_x >= a && in.mouse_x < b && in.mouse_y >= lr.y0 && in.mouse_y < lr.y1) hovered = (int)k;
				}
				if (hovered >= 0 && model.ThrowAt(spans[hovered].value - 1, cache.throw_scratch))
				{
					std::string tip, tip_cp;
					TimelineThrowText(cache.throw_scratch, tip);
					Utf8ToCp1251(tip, tip_cp);
					c.RequestTooltip(tip_cp.c_str());
				}
				continue;
			}
			runs.clear(); lettered.clear();
			float previous_end = -1e30f;
			for (size_t k = 0; k < lanes[lane].size(); ++k)
			{
				const STimelineSpan& s = lanes[lane][k];
				const float xs = TickToX(map, (float)s.from), xe = TickToX(map, (float)s.to);
				if (xe < map.x0 || xs > map.x1) continue;
				const float xa = xs < map.x0 ? map.x0 : xs, xb = xe > map.x1 ? map.x1 : xe;
				// A span that begins where the last one ended (another value) continues its rectangle; one
				// that has less than a pixel of its own joins the last.
				float a = floorf(xa);
				float b = ceilf(xb);
				if (lane == eLaneJump && b - a < mark_w) { a = floorf((xa + xb) * 0.5f - mark_w * 0.5f); b = a + mark_w; }   // centred on the run
				if (!runs.empty() && xa >= previous_end - 1e-3f && a < runs[runs.size() - 1]) a = runs[runs.size() - 1];
				if (!runs.empty() && b <= runs[runs.size() - 1]) { previous_end = xb; }
				else AddColumns(runs, a, b, true);
				previous_end = xb;
				if (in.mouse_valid && pointer_in && in.mouse_x >= xa && in.mouse_x < xb && in.mouse_y >= lr.y0 && in.mouse_y < lr.y1)
				{
					std::string tip;
					LaneTip((ETimelineLane)lane, s, tip);
					c.RequestTooltip(tip.c_str());
				}
				if (lane == eLaneJump) continue;
				TimelineSpanText((ETimelineLane)lane, s.value, text);
				if (text.empty()) continue;
				const SRect ink = d.TextInk(eFontSmall, text.c_str());
				if (d.TextWidth(eFontSmall, text.c_str()) + pad_text * 2 > floorf(xb) - ceilf(xa) || Height(ink) > Height(lr)) continue;    // no room in the segment: no letters
				lettered.push_back(k);
			}
			// The fill first, then the letters on it.
			const float fill_alpha = lane == eLaneJump ? kTimelineLaneAlpha : kTimelineLaneTallAlpha;
			for (size_t i = 0; i + 1 < runs.size(); i += 2) d.Rect(MakeRect(runs[i], lr.y0, runs[i + 1] - runs[i], Height(lr)), WithAlpha(colors[lane], fill_alpha));
			for (size_t m = 0; m < lettered.size(); ++m)
			{
				const STimelineSpan& s = lanes[lane][lettered[m]];
				TimelineSpanText((ETimelineLane)lane, s.value, text);
				const float xs = TickToX(map, (float)s.from), xe = TickToX(map, (float)s.to);
				const float xa = xs < map.x0 ? map.x0 : xs, xb = xe > map.x1 ? map.x1 : xe;
				const SRect ink = d.TextInk(eFontSmall, text.c_str());
				// The letters keep off the playhead's line: they move to its right, or are left out there.
				float tx = ceilf(xa) + pad_text;
				const float tw = d.TextWidth(eFontSmall, text.c_str());
				if (playhead_x + playhead_half >= tx - pad_text && playhead_x - playhead_half <= tx + tw + pad_text)
				{
					tx = ceilf(playhead_x + playhead_half) + pad_text;
					if (tx + tw + pad_text > floorf(xb)) continue;
				}
				d.Text(eFontSmall, tx, Snap((lr.y0 + lr.y1) * 0.5f - (ink.y0 + ink.y1) * 0.5f), Mix(colors[lane], kWhite, kChipInkMix), text.c_str());   // the ink of chips and badges
			}
		}
	}

	// Notices (spec W6): amber ticks hanging from the ruler's line, at most one in a few pixels; a
	// point notice (a near character, a tutorial callback) is half as long. The pointer over one shows
	// its reason. Pulse marks stand on a node's tick; other notices can land on any tick. Inside its own band
	// the mark's reason wins over the pip's tooltip (notice_tip_shown), the pip's tooltip shows everywhere else.
	bool notice_tip_shown = false;
	{
		const float w = c.Px(kTimelineNoticeW) < 1.f ? 1.f : c.Px(kTimelineNoticeW), h = c.Px(kTimelineNoticeH);
		const float reach = notice_gap * 0.5f > w ? notice_gap * 0.5f : w;
		for (size_t k = 0; k < cache.notices.size(); ++k)
		{
			const int mark = cache.notice_marks[k];
			const bool full = cache.marks[mark].unvouching;
			const float mh = full ? h : Snap(h * 0.5f);
			d.Rect(MakeRect(cache.notices[k], grid_top, w, mh), kWarning);
			if (in.mouse_valid && fabsf(in.mouse_x - (cache.notices[k] + w * 0.5f)) <= reach && in.mouse_y >= grid_top - reach && in.mouse_y <= grid_top + h + reach)
			{
				c.RequestTooltip(cache.mark_tips[mark].c_str());
				notice_tip_shown = true;
			}
		}
	}

	// The work range's end: a flag at the top edge on a pole that runs down from it. A press on the
	// flag is the flag's until the release, also while the flag is outside the view.
	int hovered_node = -1;
	if (flag_shown || st.tl_flag_down)
	{
		const float x = floorf(TickToX(map, (float)work_end));
		const bool visible = flag_shown && x >= map.x0 - fw && x <= map.x1 + fw;
		const float pole = c.Px(kTimelineFlagLine) < 1.f ? 1.f : c.Px(kTimelineFlagLine);
		const SRect hit = visible ? MakeRect(x - c.Px(kTimelinePipHitPad) * 0.5f, r.y0, fw + c.Px(kTimelinePipHitPad), fh + c.Px(kTimelinePipHitPad) * 0.5f) : MakeRect(r.x0, r.y0, 0, 0);
		const Id id = c.MakeId("workend");
		bool hovered = false, held = false;
		c.Behave(id, hit, hovered, held);
		if (c.Pressed(id))
		{
			st.tl_flag_down = true; st.tl_flag_moved = false; st.tl_flag_grab = c.PressX() - x; st.tl_flag_tick = work_end;
			if (c.PressDouble()) { out.work_end_changed = true; out.work_end = UINT_MAX; st.tl_flag_down = false; }
		}
		if (st.tl_flag_down)
		{
			if (held && in.mouse_valid && fabsf(in.mouse_x - c.PressX()) >= c.Px(kTimelineDragStart)) st.tl_flag_moved = true;
			// Not clamped to the path: a path that ends at the work end would hold the flag there.
			if (st.tl_flag_moved && in.mouse_valid && (held || in.released[0])) st.tl_flag_tick = (unsigned)PlaceTickAt(XToTick(map, in.mouse_x - st.tl_flag_grab));
			if (st.tl_flag_moved) { out.work_end_changed = true; out.work_end = st.tl_flag_tick; }     // while dragged, and once more on the release
			if (!held) { st.tl_flag_down = false; st.tl_flag_moved = false; }
		}
		if (visible)
		{
			d.Rect(MakeRect(x, flag.y0, pole, r.y1 - flag.y0), WithAlpha(kWarning, kTimelinePoleAlpha));
			d.RoundRect(flag, c.Px(kTimelineFlagRadius), hovered || held ? kWarning : WithAlpha(kWarning, kTimelineMarkerAlpha));
			if (hovered) c.RequestTooltip("Work range end: drag to move, double click to remove");
		}
	}
	if (!in.down[0] && !in.pressed[0]) st.tl_flag_down = false;

	// The horizon: where the prediction ends.
	float horizon_x = -1e9f;
	if (status.horizon != eHorizonNone && count > 0)
	{
		horizon_x = TickToX(map, (float)status.tick);
		if (horizon_x >= map.x0 - 0.5f && horizon_x <= map.x1 + 0.5f)
		{
			const Color color = HorizonColor(status.horizon);
			const float mw = c.Px(kTimelineMarkerW) < 1.f ? 1.f : c.Px(kTimelineMarkerW), hit = c.Px(kTimelineMarkerHit), flag_size = c.Px(kTimelineMarkerFlag);
			const float x = floorf(horizon_x) - mw * 0.5f;
			const Id id = c.MakeId("horizon");
			bool hovered = false, held = false;
			const bool clicked = c.Behave(id, MakeRect(horizon_x - hit, grid_top, hit * 2, r.y1 - grid_top), hovered, held);
			if (clicked && !out.seek) { out.seek = true; out.seek_tick = status.tick < count ? status.tick : (unsigned)(count - 1); }
			d.Rect(MakeRect(x, grid_top, mw, r.y1 - grid_top), hovered ? color : WithAlpha(color, kTimelineMarkerAlpha));
			d.Triangle(x, grid_top, x - flag_size, grid_top, x, grid_top + flag_size, color);
			if (hovered)
			{
				std::string reason;
				Utf8ToCp1251(status.reason.empty() ? std::string(HorizonText(status.horizon)) : status.reason, reason);
				if (!reason.empty()) c.RequestTooltip(reason.c_str());
			}
		}
	}

	// The epoch of an advanced world (plan 3 Task 9): the world ran live up to this tick and was frozen
	// again there; the samples before it are the live world's. A marker in the live colour, its flag
	// pointing forward, into the predicted part; a click seeks there.
	const unsigned epoch = model.WorldEpochTick();
	if (epoch > 0 && count > 0)
	{
		const float epoch_x = TickToX(map, (float)epoch);
		if (epoch_x >= map.x0 - 0.5f && epoch_x <= map.x1 + 0.5f)
		{
			const float mw = c.Px(kTimelineMarkerW) < 1.f ? 1.f : c.Px(kTimelineMarkerW), hit = c.Px(kTimelineMarkerHit), flag_size = c.Px(kTimelineMarkerFlag);
			const float x = floorf(epoch_x) - mw * 0.5f;
			const Id id = c.MakeId("epoch");
			bool hovered = false, held = false;
			// The hit area runs up through the ruler (the marker is drawn from the grid down): the pointer on the ruler's
			// part of it shows the tooltip, and a click there seeks to the epoch, not to the pointer's tick.
			const bool clicked = c.Behave(id, MakeRect(epoch_x - hit, r.y0, hit + (mw * 0.5f + flag_size > hit ? mw * 0.5f + flag_size : hit), r.y1 - r.y0), hovered, held);
			if (clicked && !out.seek) { out.seek = true; out.seek_tick = epoch < count ? epoch : (unsigned)(count - 1); }
			d.Rect(MakeRect(x, grid_top, mw, r.y1 - grid_top), hovered ? kWorldLive : WithAlpha(kWorldLive, kTimelineMarkerAlpha));
			d.Triangle(x + mw, grid_top, x + mw, grid_top + flag_size, x + mw + flag_size, grid_top, kWorldLive);     // the horizon's flag mirrored, same winding
			if (hovered)
			{
				char tip[96];
				snprintf(tip, sizeof(tip), "The world ran live to tick %u and is frozen from here on", epoch);
				c.RequestTooltip(tip);
			}
		}
	}

	// The pips: one for every reached row in the view (rows on the same tick side by side, each
	// kTimelinePipStack further right), rows closer than kTimelineClusterPx one mark with their count
	// (a mark takes rows while it is at most kTimelineClusterMaxPx wide; the next close row starts a
	// new mark, so marks never chain across the panel).
	// The pip or mark nearest to the pointer takes it. A pressed pip is the panel's until the
	// release, drawn or not: the view may move, the row may change or go.
	{
		const float reach = c.Px(kTimelinePipR) + c.Px(kTimelinePipHitPad);
		const float radius = c.Px(kTimelinePipR), radius_selected = c.Px(kTimelinePipRSelected);
		const float hot_ring = c.Px(kTimelinePipHotRing) < 1.f ? 1.f : c.Px(kTimelinePipHotRing);
		std::vector<std::pair<float, size_t> > order;            // x and row index of the reached rows in the view
		std::map<int, int> stacked;
		for (size_t i = 0; i < rows.size(); ++i)
		{
			const SNodeView& row = rows[i];
			if (!row.reached || row.tick < 0) continue;
			const float tx = TickToX(map, (float)row.tick);
			if (tx < map.x0 - radius_selected - c.Px(kTimelinePipStack) * 3 || tx > map.x1 + radius_selected) continue;      // culled by its tick
			const float x = tx + (float)(stacked[row.tick]++) * c.Px(kTimelinePipStack);
			if (x < map.x0 - radius_selected || x > map.x1 + radius_selected) continue;
			order.push_back(std::make_pair(x, i));
		}
		std::stable_sort(order.begin(), order.end());
		std::vector<SPip> pips;
		const float cluster_px = c.Px(kTimelineClusterPx), cluster_max = c.Px(kTimelineClusterMaxPx);
		for (size_t k = 0; k < order.size(); ++k)
		{
			if (!pips.empty() && order[k].first - pips.back().x1 < cluster_px && order[k].first - pips.back().x0 <= cluster_max) { pips.back().last = k; pips.back().x1 = order[k].first; continue; }
			SPip p = { k, k, order[k].first, order[k].first };
			pips.push_back(p);
		}
		// The nearest pip or mark to the pointer.
		int nearest = -1;
		float nearest_distance = 1e30f;
		for (size_t p = 0; p < pips.size(); ++p)
		{
			if (!pointer_in || !in.mouse_valid || fabsf(in.mouse_y - pip_y) > reach) continue;
			const float cx = (pips[p].x0 + pips[p].x1) * 0.5f, half = (pips[p].x1 - pips[p].x0) * 0.5f + reach;
			const float distance = fabsf(in.mouse_x - cx);
			if (distance <= half && distance <= nearest_distance) { nearest_distance = distance; nearest = (int)p; }
		}
		bool dragging = false, pressed_seen = false;
		// One pip's press, drag and release; hit is empty when the pip is not drawn.
		struct SPipBehaviour
		{
			static void Run(CContext& c, SPanelState& st, const SInput& in, int node, int tick, bool draggable, const SRect& hit, float ticks_per_pixel, STimelineResult& out, bool& hovered, bool& held, bool& dragging)
			{
				const Id id = c.MakeId("pip", node);
				hovered = held = false;
				const bool clicked = c.Behave(id, hit, hovered, held);
				if (c.Pressed(id)) { st.tl_pip_down = true; st.tl_pip_node = node; st.tl_pip_moved = false; st.tl_pip_tick = tick; st.tl_pip_draggable = draggable; st.tl_pip_delta = 0; }
				if (!st.tl_pip_down || st.tl_pip_node != node) return;
				if (in.mouse_valid)
				{
					const float dx = in.mouse_x - c.PressX();
					if (held && fabsf(dx) >= c.Px(kTimelineDragStart)) st.tl_pip_moved = true;
					st.tl_pip_delta = (int)floorf(dx * ticks_per_pixel + 0.5f);
				}
				if (held)
				{
					if (st.tl_pip_moved && st.tl_pip_draggable) { out.pip_drag = true; out.pip_node = node; out.pip_delta_ticks = st.tl_pip_delta; dragging = true; }
				}
				else
				{
					if (st.tl_pip_moved && st.tl_pip_draggable) { out.pip_drag_ended = true; out.pip_node = node; out.pip_delta_ticks = st.tl_pip_delta; }
					else if (clicked) out.pip_clicked = node;
					st.tl_pip_down = false; st.tl_pip_moved = false;
				}
			}
		};
		for (int pass = 0; pass < 2; ++pass)
		{
			for (size_t p = 0; p < pips.size(); ++p)
			{
				const SPip& pip = pips[p];
				bool any_selected = false, any_hot = false;
				for (size_t k = pip.first; k <= pip.last; ++k)
				{
					const SNodeView& row = rows[order[k].second];
					if (Selected(view, row.node)) any_selected = true;
					if (view.hot_node == row.node) any_hot = true;
				}
				if ((pass == 1) != any_selected) continue;
				const bool takes = (int)p == nearest;
				if (pip.first == pip.last)
				{
					const SNodeView& row = rows[order[pip.first].second];
					const float x = pip.x0;
					const float rr = any_selected ? radius_selected : radius;
					const Id id = c.MakeId("pip", row.node);
					const bool own = st.tl_pip_down && st.tl_pip_node == row.node;
					if (own) pressed_seen = true;
					bool hovered = false, held = false;
					const SRect hit = takes || c.Active(id) ? MakeRect(x - reach, pip_y - reach, reach * 2, reach * 2) : MakeRect(x, pip_y, 0, 0);
					SPipBehaviour::Run(c, st, in, row.node, row.tick, DraggableNode(model, doc_nodes, row.node, row.is_jump), hit, ticks_per_pixel, out, hovered, held, dragging);
					if (hovered) hovered_node = row.node;
					const bool hot = hovered || held || view.hot_node == row.node;
					if (any_selected)
					{
						// A coloured dot, a dark gap and a cyan ring: the selection shows on the dark panel.
						const float ring = c.Px(kTimelinePipRing);
						d.Circle(x, pip_y, rr + ring * 0.5f, kAccent);
						d.Circle(x, pip_y, rr - ring * 0.5f, kOnAccent);
						d.Circle(x, pip_y, rr - ring, row.color);
					}
					else d.Circle(x, pip_y, rr, row.color);
					if (hot) d.Ring(x, pip_y, rr + c.Px(kTimelinePipHotGap), hot_ring, kAccentHot);
					if (hovered && !notice_tip_shown)
					{
						char tick_text[32];
						snprintf(tick_text, sizeof(tick_text), "  tick %d", row.tick);
						std::string tip;
						Utf8ToCp1251(row.title, tip);
						tip += tick_text;
						c.RequestTooltip(tip.c_str());
					}
					continue;
				}
				// A cluster: a pill with the count; a click zooms in around the pointer's tick.
				const SNodeView& first_row = rows[order[pip.first].second];
				const SNodeView& last_row = rows[order[pip.last].second];
				char number[16];
				snprintf(number, sizeof(number), "%u", (unsigned)(pip.last - pip.first + 1));
				const float text_w = d.TextWidth(eFontSmall, number);
				const float h = Snap(small_h) > radius * 2 ? Snap(small_h) : radius * 2;
				float w = pip.x1 - pip.x0 + radius * 2;
				if (w < text_w + c.Px(kTimelineClusterPadX) * 2) w = Snap(text_w + c.Px(kTimelineClusterPadX) * 2);
				const float cx = (pip.x0 + pip.x1) * 0.5f;
				const SRect mark = MakeRect(Snap(cx - w * 0.5f), Snap(pip_y - h * 0.5f), Snap(w), h);
				const Id id = c.MakeId("cluster", first_row.node);
				bool hovered = false, held = false;
				const bool clicked = c.Behave(id, takes || c.Active(id) ? Inset(mark, -c.Px(kTimelinePipHitPad)) : MakeRect(cx, pip_y, 0, 0), hovered, held);
				if (clicked)
				{
					ZoomAround(view.timeline_first_tick, view.timeline_ticks_visible, XToTick(map, in.mouse_valid ? in.mouse_x : cx), powf(kTimelineZoomStep, kTimelineClusterZoomNotches), total);
					map.first_tick = view.timeline_first_tick; map.ticks_visible = view.timeline_ticks_visible;
				}
				const bool hot = hovered || held || any_hot;
				const Color tint = first_row.color == last_row.color ? first_row.color : kTextDim;
				if (any_selected) d.RoundRect(Inset(mark, -c.Px(kTimelinePipRing) * 0.5f), h * 0.5f + c.Px(kTimelinePipRing) * 0.5f, kAccent);
				d.RoundRect(mark, h * 0.5f, tint);
				if (hot) d.RoundRectLine(Inset(mark, -c.Px(kTimelinePipHotGap)), h * 0.5f + c.Px(kTimelinePipHotGap), hot_ring, kAccentHot);
				d.Text(eFontSmall, Snap(cx - text_w * 0.5f), Snap(mark.y0 + (h - small_h) * 0.5f), kOnAccent, number);
				if (hovered && !notice_tip_shown)
				{
					char tip[96];
					snprintf(tip, sizeof(tip), "%s nodes, tick %d to %d: click to zoom in", number, first_row.tick, last_row.tick);
					c.RequestTooltip(tip);
				}
			}
		}
		// The pressed pip that is not drawn this frame keeps its press, with an empty rectangle (Run
		// uses the tick and the draggability of the press).
		if (st.tl_pip_down && !pressed_seen)
		{
			bool hovered = false, held = false;
			SPipBehaviour::Run(c, st, in, st.tl_pip_node, st.tl_pip_tick, st.tl_pip_draggable, MakeRect(r.x0, r.y0, 0, 0), ticks_per_pixel, out, hovered, held, dragging);
		}
		if (!in.down[0] && !in.pressed[0])
		{
			// The release was not seen by the pip (a frame without the button's release): the drag still ends, once.
			if (st.tl_pip_down && st.tl_pip_moved && st.tl_pip_draggable && !out.pip_drag_ended) { out.pip_drag_ended = true; out.pip_node = st.tl_pip_node; out.pip_delta_ticks = st.tl_pip_delta; }
			st.tl_pip_down = false; st.tl_pip_moved = false;
		}
		if (dragging)       // where the pip will land: its tick at the press plus the delta
		{
			const float gx = TickToX(map, (float)(st.tl_pip_tick + st.tl_pip_delta));
			d.Ring(gx, pip_y, radius_selected, hot_ring, kAccent);
		}
	}
	if (in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y)) view.hot_node = hovered_node;

	// The playhead (the scrub's ghost while the pointer drags) with its time in a bubble.
	if (count > 0)
	{
		const float x = TickToX(map, (float)playhead);
		if (x >= r.x0 && x <= r.x1)
		{
			const float pw = c.Px(kTimelinePlayheadW) < 1.f ? 1.f : c.Px(kTimelinePlayheadW);
			d.Rect(MakeRect(floorf(x - pw * 0.5f), r.y0, pw, Height(r)), kAccent);
			d.RoundRect(bubble, bubble_h * 0.5f, kAccent);
			d.TextIn(eFontSmall, bubble, 0, 0, kOnAccent, bubble_text.c_str());
		}
	}

	// "Run live past this" on the marker of an item horizon, at its left or, with no room, its right:
	// on an opaque plate, as high as its text needs.
	if (status.horizon == eHorizonItem && count > 0 && horizon_x >= map.x0 - 0.5f && horizon_x <= map.x1 + 0.5f)
	{
		static const char* const label = "Run live past this";
		const float w = Snap(d.TextWidth(eFontSmall, label) + c.Px(kTimelineAdvancePadX) * 2), gap = c.Px(kTimelineAdvanceGap);
		float h = c.Px(kTimelineAdvanceH);
		if (h < Snap(small_h) + c.Px(kPadX)) h = Snap(small_h) + c.Px(kPadX);        // Button keeps half of kPadX free at each side
		float x = horizon_x - gap - w;
		if (x < r.x0 + pad) x = horizon_x + gap;
		// It stands above the lanes: where its row would reach into them (a small screen with a tall font,
		// now that the throws lane takes room from the speed graph) it moves up, but not onto the ruler.
		float y = r.y0 + c.Px(kTimelineAdvanceY);
		if (y + h > lanes_top) y = lanes_top - h;
		const SRect button = MakeRect(Snap(x), y, w, h);
		if (button.x1 <= r.x1 && button.x0 >= r.x0 && button.y1 <= lanes_top && button.y0 >= grid_top)
		{
			d.RoundRect(button, c.Px(kRadiusWidget), kMenuFill);
			if (Button(c, button, label, WithAlpha(kWarning, kChipFill), kWarning)) out.advance_clicked = true;
		}
	}

	d.PopClip();
	c.PopId();
}

}
