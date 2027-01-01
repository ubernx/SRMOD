// Definitions of TasEdTimelineMath.h. Compiled once per program: by the game module through
// TasEdFrontendUnit.cpp, by a standalone tool through its only source file.

#include "TasEdTimelineMath.h"

namespace tased {

namespace timeline_detail {

const float kMinVisibleTicks = kTimelineMinVisibleTicks;
const float kEndRoom = 0.05f;                    // the room after the path's end, as a part of its length
const float kMinLabelPixels = 80;
const float kSightRoom = 0.1f;                   // KeepInSight: the room beside a tick brought into the view, as a part of its width
// After the steps of the plan the ruler goes on in minutes: 2, 5, 10, 30 and 60.
const float kRulerSteps[] = { 0.01f, 0.05f, 0.1f, 0.5f, 1, 5, 10, 30, 60, 120, 300, 600, 1800, 3600 };

inline float ViewEnd(float total_ticks) { return total_ticks > 0 ? total_ticks + total_ticks * kEndRoom : 0; }

// The first tick of a view of this width, kept on the path.
inline float KeepOnPath(float first_tick, float ticks_visible, float total_ticks)
{
	float last_first = ViewEnd(total_ticks) - ticks_visible;
	if (last_first < 0) last_first = 0;
	if (first_tick > last_first) first_tick = last_first;
	if (first_tick < 0) first_tick = 0;
	return first_tick;
}

}   // namespace timeline_detail

float TickToX(const STimelineMap& m, float tick)
{
	if (!(m.ticks_visible > 0) || m.x1 == m.x0) return m.x0;
	return m.x0 + (tick - m.first_tick) * (m.x1 - m.x0) / m.ticks_visible;
}

float XToTick(const STimelineMap& m, float x)
{
	if (!(m.ticks_visible > 0) || m.x1 == m.x0) return m.first_tick;
	return m.first_tick + (x - m.x0) * m.ticks_visible / (m.x1 - m.x0);
}

void ZoomAround(float& first_tick, float& ticks_visible, float anchor_tick, float factor, float total_ticks)
{
	using namespace timeline_detail;
	if (!(factor > 0)) return;
	// Where the anchor sits in the view, as a part of its width, stays where it is.
	const float part = ticks_visible > 0 ? (anchor_tick - first_tick) / ticks_visible : 0;
	float visible = ticks_visible / factor;
	float most = ViewEnd(total_ticks);
	if (most < kMinVisibleTicks) most = kMinVisibleTicks;
	if (visible > most) visible = most;
	if (visible < kMinVisibleTicks) visible = kMinVisibleTicks;
	first_tick = KeepOnPath(anchor_tick - part * visible, visible, total_ticks);
	ticks_visible = visible;
}

void Pan(float& first_tick, float ticks_visible, float delta_ticks, float total_ticks)
{
	first_tick = timeline_detail::KeepOnPath(first_tick + delta_ticks, ticks_visible, total_ticks);
}

void KeepInSight(float& first_tick, float ticks_visible, float tick, float total_ticks)
{
	using namespace timeline_detail;
	if (!(ticks_visible > 0)) return;
	const float room = ticks_visible * kSightRoom;
	if (tick < first_tick) first_tick = tick - room;
	else if (tick > first_tick + ticks_visible) first_tick = tick + room - ticks_visible;
	else return;
	first_tick = KeepOnPath(first_tick, ticks_visible, total_ticks);
}

float RulerStepSeconds(float seconds_visible, float pixels)
{
	using namespace timeline_detail;
	const int count = (int)(sizeof(kRulerSteps) / sizeof(kRulerSteps[0]));
	if (!(seconds_visible > 0)) return kRulerSteps[0];
	for (int i = 0; i < count; ++i)
		if (kRulerSteps[i] * pixels >= kMinLabelPixels * seconds_visible) return kRulerSteps[i];
	return kRulerSteps[count - 1];                                   // the last step there is
}

}
