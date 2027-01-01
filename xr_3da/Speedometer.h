#ifndef XR_3DA_SPEEDOMETER_H_INCLUDED
#define XR_3DA_SPEEDOMETER_H_INCLUDED
#pragma once

class ENGINE_API CGameFont;

ENGINE_API BOOL SpeedometerEnabled();
ENGINE_API void SpeedometerRender(CGameFont& font);
ENGINE_API void SpeedometerReset();
// The speedometer's totals since its last reset: time (s), horizontal distance (m) and the updates that added
// time (at most one per frame).
ENGINE_API void SpeedometerGetTotals(double& total_time, double& distance, u32& calls);
ENGINE_API BOOL ShowPositionEnabled();
ENGINE_API void ShowPositionRender(CGameFont& font);

#endif // XR_3DA_SPEEDOMETER_H_INCLUDED
