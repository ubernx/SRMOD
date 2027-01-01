#pragma once

// The timeline's arithmetic: ticks to pixels and back, zooming, panning and the ruler's step.
// Definitions are in SrmUiTimelineMath.inl.
//
// A map shows ticks_visible ticks from first_tick between the pixels x0 and x1; the line goes on
// outside them. A view stays on the path: it starts at tick 0 at the earliest and ends at most a
// twentieth of the path's length after its end (total_ticks plus 5 %).

namespace srmui {

struct STimelineMap { float x0, x1; float first_tick, ticks_visible; };
const float kTimelineMinVisibleTicks = 20;                     // the least a view shows
float TickToX(const STimelineMap& m, float tick); float XToTick(const STimelineMap& m, float x);
void  ZoomAround(float& first_tick, float& ticks_visible, float anchor_tick, float factor, float total_ticks);   // keeps the anchor under the pointer; 20 ticks minimum, the whole path plus 5 % maximum
void  Pan(float& first_tick, float ticks_visible, float delta_ticks, float total_ticks);
// Scrolls the view, kept on the path, so that tick is in it: a tick before the view comes to a
// tenth of its width from the left edge, one after it to a tenth from the right; a tick already in
// the view leaves it where it is.
void  KeepInSight(float& first_tick, float ticks_visible, float tick, float total_ticks);
float RulerStepSeconds(float seconds_visible, float pixels);     // 0.01, 0.05, 0.1, 0.5, 1, 5, 10, 30, 60, 120, 300, 600, 1800, 3600: the smallest step with labels at least 80 px apart

}
