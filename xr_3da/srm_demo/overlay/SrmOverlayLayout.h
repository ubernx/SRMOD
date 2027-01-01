#pragma once

// The drawing of the timer panel, the speedometer and the position overlay as templates over a font
// (design 6.3). The live game draws through them with an adaptor
// over CGameFont (SRMOverlay.h), the demo player with CListFont (SrmListFont.h), so both lay out the same strings with
// the same arithmetic.
//
// A font F gives:
//   float DeviceHeight(), GetHeight(), CurrentHeight(); void SetHeight(float), SetHeightI(float);
//   void SetInterval(float x, float y); SFontScale Scale(); void SetScale(float x, float y);
//   void SetColor(uint32_t argb); void SetAlign(int);   (0 left, 1 right, 2 centre, as CGameFont)
//   float SizeOf(const char*), SizeOf(char);
//   void Out(float x, float y, const char* text);       (the text as it is, never a format)
//   void Flush();                                       (the strings are drawn with the scale and interval in force now)
//
// Pure: standard library only, nothing throws, nothing allocates.

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../SpeedrunTimerMath.h"
#include "SrmOverlayTypes.h"

// The engine marks parts of the CRT as deprecated (C4995) in the files that include these headers.
#pragma warning(push)
#pragma warning(disable: 4995)

// The live game compiles these as fp:precise and xrGame as fp:fast: without this a text can land a pixel off.
#pragma float_control(precise, on, push)

namespace srmd {

const char* const kOverlayTitle = "S.T.A.L.K.E.R.: Shadow of Chernobyl";
const char* const kSpeedLabels[SL_COUNT] = {
	"ups:\t", "accl:\t", "jerk:\t", "vups:\t", "avg:\t", "dist:\t", "max:\t", "jmax:\t", "gap:\t", "javg:\t"
};

// --------------------------------------------------------------------------------------------- the texts of the timer

// "+888:88.8888" with parentheses at most.
inline void BuildTimeWidthSample(char (&out)[24], int precision, bool include_sign = false, bool include_parentheses = false)
{
	if (precision < 0)
		precision = 0;
	if (precision > 4)
		precision = 4;

	size_t n = 0;
	if (include_parentheses)
		out[n++] = '(';
	if (include_sign)
		out[n++] = '+';
	for (const char* p = "888:88"; *p; ++p)
		out[n++] = *p;
	if (precision > 0) {
		out[n++] = '.';
		for (int i = 0; i < precision; ++i)
			out[n++] = '8';
	}
	if (include_parentheses)
		out[n++] = ')';
	out[n] = 0;
}

inline void FormatTime(double seconds, int precision, char* buffer, size_t buffer_size)
{
	if (!buffer || !buffer_size)
		return;

	if (seconds < 0.0)
		seconds = 0.0;

	if (precision < 0)
		precision = 0;
	if (precision > 4)
		precision = 4;

	static const uint32_t factors[] = { 1, 10, 100, 1000, 10000 };
	const uint32_t factor = factors[precision];
	const uint64_t total_units = (uint64_t)floor(seconds * double(factor) + 1e-6);
	const uint64_t units_per_minute = 60ULL * factor;
	const uint64_t minutes = total_units / units_per_minute;
	const uint32_t seconds_part = (uint32_t)((total_units / factor) % 60ULL);
	const uint32_t fractional_part = (uint32_t)(total_units % factor);

	if (precision > 0)
		sprintf_s(buffer, buffer_size, "%I64u:%02u.%0*u", minutes, seconds_part, precision, fractional_part);
	else
		sprintf_s(buffer, buffer_size, "%I64u:%02u", minutes, seconds_part);
}

inline void FormatDelta(double seconds, int precision, char* buffer, size_t buffer_size)
{
	if (!buffer || !buffer_size)
		return;

	const char sign = (seconds < 0.0) ? '-' : '+';
	const double absolute_seconds = fabs(seconds);
	char time_buffer[64] = { 0 };

	if (absolute_seconds < 60.0) {
		double truncated = absolute_seconds;
		if (precision > 0) {
			const double factor = pow(10.0, precision);
			truncated = floor(absolute_seconds * factor + 1e-6) / factor;
			sprintf_s(time_buffer, sizeof(time_buffer), "%.*f", precision, truncated);
			while (strlen(time_buffer) > 0 && time_buffer[strlen(time_buffer) - 1] == '0')
				time_buffer[strlen(time_buffer) - 1] = 0;
			if (strlen(time_buffer) > 0 && time_buffer[strlen(time_buffer) - 1] == '.')
				time_buffer[strlen(time_buffer) - 1] = 0;
		} else {
			// The engine's iFloor takes a float.
			sprintf_s(time_buffer, sizeof(time_buffer), "%d", (int)floorf((float)truncated));
		}
	} else {
		FormatTime(absolute_seconds, precision, time_buffer, sizeof(time_buffer));
	}

	sprintf_s(buffer, buffer_size, "%c%s", sign, time_buffer);
}

// One line of the speedometer as it is drawn.
inline void FormatSpeedLine(char (&buffer)[128], bool labels, ESpeedLine line, double value)
{
	// Cut, not sprintf_s: a demo can hold any value, and a text that does not fit would end the process there.
	if (labels)
		_snprintf_s(buffer, sizeof(buffer), _TRUNCATE, "%s %.3f", kSpeedLabels[line], value);
	else
		_snprintf_s(buffer, sizeof(buffer), _TRUNCATE, "%.3f", value);
}

// yaw and pitch as the position overlay shows them: radians brought into -PI .. PI (the engine's
// angle_normalize_signed), then degrees.
inline float OverlayDegrees(float radians)
{
	const float pi = 3.1415926535897932384626433832795f, two_pi = 6.2831853071795864769252867665590f;
	if (!(radians >= -pi && radians <= pi)) {
		const float div = radians / two_pi;
		int rnd = (div > 0) ? (int)floorf(div) : (int)ceilf(div);
		const float frac = div - rnd;
		radians = (frac < 0 ? 1.f + frac : frac) * two_pi;
		if (radians > pi)
			radians -= two_pi;
	}
	return radians * 180.0f / pi;
}

// --------------------------------------------------------------------------------------------- the timer panel

namespace overlay_detail {

template <class F> void ApplyFontScale(F& font, float old_di, float scale)
{
	font.SetHeightI(old_di * scale);
	font.SetInterval(scale, 1.0f);
	font.SetScale(scale, scale);
}

template <class F> float TextWidth(F& font, const char* value)
{
	return font.SizeOf(value) * font.Scale().x;
}

template <class F> void DrawPair(F& font, float label_x, float value_x, float y, uint32_t label_color, uint32_t value_color,
	const char* label, const char* value)
{
	font.SetColor(label_color);
	font.Out(label_x, y, label);
	font.SetColor(value_color);
	font.Out(value_x, y, value);
}

template <class F> void OutRightAligned(F& font, float right_x, float y, const char* value)
{
	const float width = font.SizeOf(value) * font.Scale().x;
	font.Out(right_x - width, y, value);
}

inline float Max(float a, float b) { return a > b ? a : b; }

}	// namespace overlay_detail

// P, the values of the panel:
//   const char* Category(); uint32_t Count();             the splits of the configuration
//   const char* Name(i), RefText(i); bool HasRef(i); double Ref(i);
//   uint32_t Done();                                      splits made (done, skipped or unknown)
//   uint32_t State(i); bool Known(i); double Time(i);     ESplitShown; Time is the run time and valid when Known
//   const char* TimeText(i);                              a recorded text of the time column, NULL: computed
//   const char* DeltaText(i, uint32_t& colour);           a recorded delta with its colour, NULL: computed
//   double Rta(), Igt(), Map(); bool Counting(), ShowTotal(); double Total();
// chain_x, chain_right, chain_y: where the chain code goes, after the flush. The font keeps the last height, interval and
// scale: the caller takes GetHeight() before and restores after it has drawn what follows the panel.
template <class F, class P>
void DrawTimerPanel(F& font, const P& panel, const STimerLook& look, float& chain_x, float& chain_right, float& chain_y)
{
	using namespace overlay_detail;
	// The panel is drawn at 53-bit precision in every run, so its times and their differences (Map, split rows)
	// show the exact time (tick time included) and a long run's large values lose nothing.
	SSrmPrecise precise(true);

	const int precision = look.precision;
	const float old_height = font.GetHeight();
	const float old_di = (font.DeviceHeight() > 0) ? (old_height / font.DeviceHeight()) : old_height;
	const bool panel_counting = panel.Counting();

	float user_size = look.size;
	if (user_size < 0.0001f)
		user_size = 1.0f;

	const float base_scale = user_size;
	const float x = float(look.x);
	float y = float(look.y);
	const float panel_width = 420.0f * base_scale;
	const float heading_center_x = x + panel_width * 0.5f;
	const float panel_right_x = x + 405.0f * base_scale;

	ApplyFontScale(font, old_di, base_scale);
	font.SetColor(look.heading);
	font.SetAlign(2);
	font.Out(heading_center_x, y, kOverlayTitle);
	y += font.CurrentHeight();
	font.Out(heading_center_x, y, panel.Category());
	y += font.CurrentHeight() * 1.25f;
	const float rows_y = y;

	ApplyFontScale(font, old_di, base_scale * 1.1f);
	font.SetAlign(0);
	const float timer_region_left = x + panel_width * 0.5f;
	const float timer_region_right = panel_right_x;
	const float timer_label_gap = 14.0f * base_scale;
	char timer_value_sample[24];
	BuildTimeWidthSample(timer_value_sample, precision);
	const float timer_value_width = TextWidth(font, timer_value_sample);
	float timer_label_width = 0.0f;
	if (look.real_time)
		timer_label_width = Max(timer_label_width, TextWidth(font, "RTA"));
	if (look.run_time)
		timer_label_width = Max(timer_label_width, TextWidth(font, "IGT"));
	if (look.map_time)
		timer_label_width = Max(timer_label_width, TextWidth(font, "Map"));
	timer_label_width = Max(timer_label_width, TextWidth(font, "Total"));
	const float timer_group_width = timer_label_width + timer_label_gap + timer_value_width;
	float timer_group_left = timer_region_left + (timer_region_right - timer_region_left - timer_group_width) * 0.5f;
	if (timer_group_left < timer_region_left)
		timer_group_left = timer_region_left;
	const float timer_group_right = timer_group_left + timer_group_width;
	const float timer_label_x = x;
	const float timer_value_slot_left = timer_group_right - timer_value_width;
	const float timer_value_slot_right = timer_group_right;
	const float timer_value_sample_width = Max(timer_value_width, TextWidth(font, "0:00"));
	float timer_value_left = timer_value_slot_left + (timer_value_slot_right - timer_value_slot_left - timer_value_sample_width) * 0.5f;
	if (timer_value_left < timer_value_slot_left)
		timer_value_left = timer_value_slot_left;
	if (look.real_time) {
		char buffer[64];
		const double rta_value = panel.Rta();
		FormatTime(rta_value, precision, buffer, sizeof(buffer));
		const uint32_t color = srm_row_idle(panel_counting, rta_value) ? look.real_idle : look.real_active;
		DrawPair(font, timer_label_x, timer_value_left, y, color, color, "RTA", buffer);
		y += font.CurrentHeight() * 0.9f;
	}
	if (look.run_time) {
		char buffer[64];
		const double run_value = panel.Igt();
		FormatTime(run_value, precision, buffer, sizeof(buffer));
		const uint32_t color = srm_row_idle(panel_counting, run_value) ? look.run_idle : look.run_active;
		DrawPair(font, timer_label_x, timer_value_left, y, color, color, "IGT", buffer);
		y += font.CurrentHeight() * 0.9f;
	}
	if (look.map_time) {
		char buffer[64];
		const double map_value = panel.Map();
		FormatTime(map_value, precision, buffer, sizeof(buffer));
		const uint32_t color = srm_row_idle(panel_counting, map_value) ? look.map_idle : look.map_active;
		DrawPair(font, timer_label_x, timer_value_left, y, color, color, "Map", buffer);
		y += font.CurrentHeight() * 0.9f;
	}

	ApplyFontScale(font, old_di, base_scale);
	y += font.CurrentHeight() * 0.35f;
	const float split_column_gap = 12.0f * base_scale;
	char split_time_sample[24], split_delta_sample[24];
	BuildTimeWidthSample(split_time_sample, precision);
	BuildTimeWidthSample(split_delta_sample, precision, true, true);
	const float split_time_width = TextWidth(font, split_time_sample);
	const float split_delta_width = TextWidth(font, split_delta_sample);
	const float time_column_x = panel_right_x;
	const float split_columns_left = time_column_x - split_time_width - split_column_gap - split_delta_width;
	const float delta_column_x = split_columns_left + split_delta_width;

	if (look.splits) {
		uint32_t window_start = 0;
		const uint32_t completed_count = panel.Done();
		if (completed_count >= kOverlaySplitWindow)
			window_start = completed_count - kOverlaySplitWindow + 1;

		const uint32_t count = panel.Count();
		const uint32_t window_end = (window_start + kOverlaySplitWindow < count) ? window_start + kOverlaySplitWindow : count;
		for (uint32_t i = window_start; i < window_end; ++i) {
			char time_buffer[64] = { 0 };
			char delta_buffer[64] = { 0 };
			const char* time_text = time_buffer;
			const char* delta_text = 0;		// the whole text of the delta column
			char delta_display[96];
			uint32_t delta_color = look.splits_times;

			if (i < completed_count) {
				if (panel.State(i) == SPS_SKIPPED) {
					time_text = " - ";
				} else if (!panel.Known(i) || (!look.splits_absolute && i > 0 && !panel.Known(i - 1))) {
					time_text = "?";
				} else {
					double display_time = panel.Time(i);
					if (!look.splits_absolute) {
						display_time -= (i == 0) ? 0.0 : panel.Time(i - 1);
					}
					FormatTime(display_time, precision, time_buffer, sizeof(time_buffer));

					if (panel.HasRef(i)) {
						double comparison_time = panel.Ref(i);
						if (look.splits_absolute) {
							comparison_time = 0.0;
							for (uint32_t j = 0; j <= i && j < count; ++j) {
								if (panel.HasRef(j))
									comparison_time += panel.Ref(j);
							}
						}
						FormatDelta(display_time - comparison_time, precision, delta_buffer, sizeof(delta_buffer));
						delta_color = (display_time <= comparison_time) ? 0xFF00FF00u : 0xFFFF0000u;
						sprintf_s(delta_display, sizeof(delta_display), "(%s)", delta_buffer);
						delta_text = delta_display;
					}
				}
				// A recorded text of the row wins.
				if (const char* recorded = panel.TimeText(i))
					time_text = recorded;
				uint32_t recorded_color = delta_color;
				if (const char* recorded = panel.DeltaText(i, recorded_color)) {
					delta_text = recorded;
					delta_color = recorded_color;
				}
			} else if (panel.HasRef(i)) {
				FormatTime(panel.Ref(i), precision, time_buffer, sizeof(time_buffer));
			} else {
				time_text = panel.RefText(i);
			}

			font.SetColor(look.splits_maps);
			font.Out(x, y, panel.Name(i));
			font.SetColor(look.splits_times);
			OutRightAligned(font, time_column_x, y, time_text);
			if (delta_text) {
				font.SetColor(delta_color);
				OutRightAligned(font, delta_column_x, y, delta_text);
			}
			y += font.CurrentHeight();
		}
	}

	y += font.CurrentHeight() * 0.35f;
	char buffer[64] = { 0 };
	if (panel.ShowTotal())
		FormatTime(panel.Total(), precision, buffer, sizeof(buffer));
	DrawPair(font, timer_label_x, timer_value_left, y, look.total_label, look.total_time, "Total", buffer);

	font.Flush();

	chain_x = x;
	chain_right = Max(x + panel_width, timer_value_left + timer_value_width);
	chain_y = rows_y;
}

// --------------------------------------------------------------------------------------------- speedometer, position

namespace overlay_detail {

// One character at a time, so that the horizontal spacing is the scaled one.
template <class F> void DrawTextScaled(F& font, const char* text, float scale_mul, float x, float y)
{
	float curx = x;
	for (int i = 0; text[i]; ++i) {
		const char one[2] = { text[i], 0 };
		font.Out(curx, y, one);
		curx += font.SizeOf(text[i]) * scale_mul;
	}
}

}	// namespace overlay_detail

// text_or_null[line]: a recorded text that is drawn instead of the value; the array may hold NULLs.
template <class F>
void DrawSpeedometer(F& font, const double value[SL_COUNT], const char* const text_or_null[SL_COUNT], const SSpeedLook& look)
{
	// Preserve current state
	const float old_height = font.GetHeight();
	const float old_di = (font.DeviceHeight() > 0) ? (old_height / font.DeviceHeight()) : old_height;
	const SFontScale old_scale = font.Scale();

	// Apply unified size: scale both font height and global font scale uniformly
	const float default_size = 2.0f;
	float user_size = look.size;
	if (user_size < 0.0001f) user_size = default_size;
	const float scale_mul = user_size / default_size;

	// device-independent height, so that it scales across resolutions
	font.SetHeightI(old_di * scale_mul);
	font.SetInterval(scale_mul, scale_mul);
	font.SetScale(scale_mul, scale_mul);

	font.SetColor(0xFFFFFFFF);
	font.SetAlign(0);

	const float cur_x = float(look.x);
	float cur_y = float(look.y);
	const float line_h = font.CurrentHeight();

	for (int i = 0; i < SL_COUNT; ++i) {
		if (!look.line[i])
			continue;
		char buffer[128];
		const char* text = text_or_null[i];
		if (!text) {
			FormatSpeedLine(buffer, look.labels, ESpeedLine(i), value[i]);
			text = buffer;
		}
		overlay_detail::DrawTextScaled(font, text, scale_mul, cur_x, cur_y);
		cur_y += line_h;
	}

	// Drawn at once, so that the scaling takes effect
	font.Flush();

	font.SetHeight(old_height);
	font.SetInterval(1.0f, 1.0f);
	font.SetScale(old_scale.x, old_scale.y);
}

// text_or_null[0..3]: recorded texts of the lines pos, yaw, pitch, level.
template <class F>
void DrawPosition(F& font, const SPositionValues& v, const char* const text_or_null[4], const SPositionLook& look)
{
	const float old_height = font.GetHeight();
	const float old_di = (font.DeviceHeight() > 0) ? (old_height / font.DeviceHeight()) : old_height;
	const SFontScale old_scale = font.Scale();

	const float default_size = 2.0f;
	float user_size = look.size;
	if (user_size < 0.0001f)
		user_size = default_size;
	const float scale_mul = user_size / default_size;

	font.SetHeightI(old_di * scale_mul);
	font.SetInterval(scale_mul, scale_mul);
	font.SetScale(scale_mul, scale_mul);

	const float origin_x = float(look.x);
	float cur_y = float(look.y);
	const float line_h = font.CurrentHeight();

	font.SetColor(0xFFFFFFFF);
	font.SetAlign(0);

	for (int i = 0; i < 4; ++i) {
		char buffer[256];
		const char* text = text_or_null[i];
		if (!text) {
			text = buffer;
			switch (i) {
			case 0:
				if (v.actor)
					sprintf_s(buffer, sizeof(buffer), "pos: %.3f %.3f %.3f", v.position[0], v.position[1], v.position[2]);
				else
					sprintf_s(buffer, sizeof(buffer), "pos: n/a");
				break;
			case 1:
				if (v.actor)
					sprintf_s(buffer, sizeof(buffer), "yaw: %.3f", v.yaw);
				else
					sprintf_s(buffer, sizeof(buffer), "yaw: n/a");
				break;
			case 2:
				if (v.actor)
					sprintf_s(buffer, sizeof(buffer), "pitch: %.3f", v.pitch);
				else
					sprintf_s(buffer, sizeof(buffer), "pitch: n/a");
				break;
			default:
				_snprintf_s(buffer, sizeof(buffer), _TRUNCATE, "level: %s", v.level ? v.level : "<not loaded>");
				break;
			}
		}
		overlay_detail::DrawTextScaled(font, text, scale_mul, origin_x, cur_y);
		cur_y += line_h;
	}

	font.Flush();

	font.SetHeight(old_height);
	font.SetInterval(1.0f, 1.0f);
	font.SetScale(old_scale.x, old_scale.y);
}

}	// namespace srmd

#pragma float_control(pop)
#pragma warning(pop)
