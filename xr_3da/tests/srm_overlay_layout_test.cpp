// Standalone test of srm_demo/overlay/SrmOverlayLayout.h and SrmListFont.h (design
// 6.3 and 6.4): the places of the panel and of the speedometer against places
// computed by hand from a font whose glyphs are all 10 wide and whose lines are 20 high, and bit by bit against the
// drawing of the live overlays before it was shared.
//
//   cmd /c "xr_3da\tests\build_srm_test.bat srm_overlay_layout_test /O2 /arch:SSE"              as XR_3DA calculates
//   set SRM_TEST_OUT=srm_overlay_layout_test_x87 and the same with /DSRM_TEST_X87_24              with its x87 precision
//   set SRM_TEST_OUT=srm_overlay_layout_test_fast and the same with /fp:fast /DSRM_TEST_X87_24    as xrGame calculates
#define _CRT_SECURE_NO_WARNINGS
#include <memory>
#include <random>

#include "srm_overlay_fake.h"

static bool Near(float a, float b) { return fabsf(a - b) < 0.01f; }

static void At(const SLiveList& list, const char* text, float x, float y, uint32_t colour, int nth = 0)
{
	const S2DCmd* c = Find(list, text, nth);
	if (!check(c != NULL, std::string("no text '") + text + "'"))
		return;
	const S2DVertex& v = list.vtx[c->first_vertex];
	char b[200];
	snprintf(b, sizeof(b), "'%s' at %g %g colour %08x, expected %g %g %08x", text, v.x, v.y, c->colour, x, y, colour);
	check(Near(v.x, x) && Near(v.y, y) && c->colour == colour, b);
}

static SFakePanel Panel()
{
	SFakePanel p;
	p.rows = {
		{ "Cordon", "0:13", true, 13.0, SPS_DONE, true, 12.5 },
		{ "Garbage", "0:30", true, 30.0, SPS_SKIPPED, true, 20.0 },
		{ "Agroprom", "0:50", true, 50.0, SPS_DONE, true, 75.25 },
		{ "Dark", "1:01", true, 61.0, SPS_PENDING, false, 0 },
		{ "Bar", "-", false, 0, SPS_PENDING, false, 0 },
	};
	p.done = 3;
	p.rta = 75.9999;
	p.igt = 0;
	p.map = 0.5;
	return p;
}

static void test_panel(SLiveList& list)
{
	list.Clear(1920, 1000);
	const SFakePanel p = Panel();
	const STimerLook look = TimerLook();
	CListFont font(list);
	font.Begin(0, 11, g_table.t, 7, 20.f);
	float left = -1, right = -1, chain_y = -1;
	DrawTimerPanel(font, p, look, left, right, chain_y);

	// The headings at size 1, centred at 210; the rows of the times at 1.1: a value is 10 glyphs, 10 x 1.1 x 1.1 = 121,
	// "Total" 60.5, so the group of 195.5 is held at 210 and the values start at 405.5 - 121.
	At(list, kOverlayTitle, 210, 0, look.heading);
	At(list, "Any% (Novice, 1.0000)", 210, 20, look.heading);
	At(list, "RTA", 0, 45, look.real_active);
	At(list, "1:15.999", 284.5f, 45, look.real_active);
	At(list, "IGT", 0, 64.8f, look.run_idle);
	At(list, "0:00.000", 284.5f, 64.8f, look.run_idle);		// stands at 0: idle
	At(list, "Map", 0, 84.6f, look.map_active);
	At(list, "0:00.500", 284.5f, 84.6f, look.map_active);
	check(Near(chain_y, 45) && left == 0 && Near(right, 420), "the place of the chain code");
	// Splits at size 1 from 111.4: the time column ends at 405, the delta column at 405 - 100 - 12 = 293.
	At(list, "Cordon", 0, 111.4f, look.splits_maps);
	At(list, "0:12.500", 325, 111.4f, look.splits_times);
	At(list, "(-0.5)", 233, 111.4f, 0xFF00FF00u);
	At(list, "Garbage", 0, 131.4f, look.splits_maps);
	At(list, " - ", 375, 131.4f, look.splits_times);
	At(list, "Agroprom", 0, 151.4f, look.splits_maps);
	At(list, "0:55.250", 325, 151.4f, look.splits_times);
	At(list, "(+5.25)", 223, 151.4f, 0xFFFF0000u);
	At(list, "Dark", 0, 171.4f, look.splits_maps);
	At(list, "1:01.000", 325, 171.4f, look.splits_times);
	At(list, "Bar", 0, 191.4f, look.splits_maps);
	At(list, "-", 395, 191.4f, look.splits_times);
	At(list, "Total", 0, 218.4f, look.total_label);
	check(list.count == 8 + 3 + 2 + 3 + 2 + 2 + 1, "no value behind Total without a finish");

	const S2DCmd* title = Find(list, kOverlayTitle);
	check(title && title->align == 2 && title->text_height == 20 && title->text_scale == 1 && title->group == 11 &&
		title->font == kLiveIds && title->texture == 7 && title->prim == 3 && title->blender == 3, "the command of a text");
	const S2DCmd* rta = Find(list, "RTA");
	// Strings are drawn with the scale in force at the flush: the last one of the panel, 1.
	check(rta && rta->text_scale == 1.f && Near(rta->text_height, 22), "height of the Out, scale of the flush");
	check(list.Table(0) && list.Table(0)[kFontIntervalX] == 1.f && !list.Table(1), "the table of the overlay");

	// Finished: the value behind Total, and absolute times against the sums of the references.
	SFakePanel q = Panel();
	q.show_total = true;
	q.total = 75.25;
	STimerLook abs_look = look;
	abs_look.splits_absolute = true;
	list.Clear(1920, 1000);
	DrawPanel(list, q, abs_look);
	At(list, "1:15.250", 284.5f, 218.4f, look.total_time, 1);
	At(list, "0:12.500", 325, 111.4f, look.splits_times);
	At(list, "1:15.250", 325, 151.4f, look.splits_times);
	At(list, "(-17.75)", 213, 151.4f, 0xFF00FF00u);		// 75.25 - (13 + 30 + 50)

	// Recorded texts of a row win over the computed ones.
	SFakePanel w = Panel();
	w.time_text = "0:12.4";
	w.delta_text = "(-0.6)";
	list.Clear(1920, 1000);
	DrawPanel(list, w, look);
	At(list, "0:12.4", 345, 111.4f, look.splits_times);
	At(list, "(-0.6)", 233, 111.4f, 0xFF123456u);
}

static void test_unknown(SLiveList& list)
{
	SFakePanel p;
	p.rows = {
		{ "a", "0:10", true, 10.0, SPS_UNKNOWN, false, 0 },
		{ "b", "0:10", true, 10.0, SPS_UNKNOWN, true, 93.0 },
		{ "c", "0:10", true, 10.0, SPS_DONE, true, 100.0 },
	};
	p.done = 3;
	STimerLook look = TimerLook();
	list.Clear(1920, 1000);
	DrawPanel(list, p, look);
	check(Find(list, "?", 1) && !Find(list, "?", 2) && Find(list, "0:07.000") && !Find(list, "(+1:23.000)"),
		"relative: unknown rows and the row behind an unknown one");
	look.splits_absolute = true;
	list.Clear(1920, 1000);
	DrawPanel(list, p, look);
	check(Find(list, "?") && !Find(list, "?", 1) && Find(list, "1:33.000") && Find(list, "1:40.000"),
		"absolute: the last unknown split shows its time");
	p.done = 2;
	look.splits_absolute = false;
	p.rows[0].known = p.rows[1].known = false;
	list.Clear(1920, 1000);
	DrawPanel(list, p, look);
	check(Find(list, "?", 1) && Find(list, "0:10.000"), "pending behind unknown shows its reference");
}

static void test_window_and_precision(SLiveList& list)
{
	static const char* const names[14] = { "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "s12", "s13" };
	SFakePanel p;
	for (int i = 0; i < 14; ++i)
		p.rows.push_back({ names[i], "-", false, 0, SPS_DONE, true, double(i + 1) });
	p.done = 12;
	list.Clear(1920, 1000);
	DrawPanel(list, p, TimerLook());
	check(!Find(list, "s2") && Find(list, "s3") && Find(list, "s12") && !Find(list, "s13"), "the window of ten rows");

	static const char* const want[6] = { "1:15", "1:15.9", "1:15.99", "1:15.999", "1:15.9999", "1:15.9999" };
	SFakePanel q = Panel();
	for (int precision = 0; precision <= 5; ++precision) {
		STimerLook look = TimerLook();
		look.precision = precision;
		list.Clear(1920, 1000);
		DrawPanel(list, q, look);
		check(Find(list, want[precision]) != NULL, std::string("precision: ") + want[precision]);
	}
	char b[64];
	FormatDelta(-65.5, 2, b, sizeof(b));
	check(!strcmp(b, "-1:05.50"), "a delta of a minute and more");
	FormatDelta(2.0, 3, b, sizeof(b));
	check(!strcmp(b, "+2"), "trailing zeros stripped");
	FormatDelta(2.75, 0, b, sizeof(b));
	check(!strcmp(b, "+2"), "no decimals");
}

static void test_speed_and_join(SLiveList& list)
{
	double value[SL_COUNT] = {};
	value[SL_HORIZONTAL] = 1.5;
	SSpeedLook look = SpeedLook();
	look.x = 100;
	look.y = 200;
	look.size = 4.f;
	look.line[SL_AVERAGE] = look.line[SL_DISTANCE] = false;
	list.Clear(1920, 1080);
	DrawSpeed(list, look, value);
	// Size 4: height 40, interval and scale 2; a line is 80 further down, and the characters join into one text.
	check(list.count == 2, "one command per line");
	At(list, "ups:\t 1.500", 100, 200, 0xFFFFFFFFu);
	At(list, "vups:\t 0.000", 100, 280, 0xFFFFFFFFu);
	const S2DCmd* c = Find(list, "ups:\t 1.500");
	check(c && c->text_height == 40 && c->text_scale == 2 && c->group == 12 && c->font == kLiveIds + 1, "size and ids");
	check(list.Table(1) && list.Table(1)[kFontIntervalX] == 2.f, "the interval of the flush");

	// A recorded text in place of the value, and no labels.
	const char* text[SL_COUNT] = {};
	text[SL_HORIZONTAL] = "ups:\t 9.999";
	list.Clear(1920, 1080);
	DrawSpeed(list, look, value, 12, text);
	check(Find(list, "ups:\t 9.999") != NULL, "a recorded line");
	look.labels = false;
	list.Clear(1920, 1080);
	DrawSpeed(list, look, value);
	check(Find(list, "1.500") != NULL, "without labels");

	// Joining: only left-aligned texts of one colour that continue each other; the scale and interval of the flush.
	list.Clear(1920, 1080);
	CListFont font(list);
	font.Begin(3, 3, g_table.t, 1, 20.f);
	font.Out(0, 0, "a");
	font.Out(30, 0, "b");
	font.Out(60, 0, "c");			// continues at the scale of the flush (3 x interval 1)
	font.SetColor(0xFF000001u);
	font.Out(90, 0, "d");
	font.SetColor(0xFFFFFFFFu);
	font.SetAlign(2);
	font.Out(120, 0, "e");
	font.Out(150, 0, "f");
	font.SetAlign(0);
	font.Out(200, 0, "");
	font.SetScale(3, 3);
	font.Flush();
	check(list.count == 4 + 0 + 0 && Find(list, "abc") && Find(list, "d") && Find(list, "e") && Find(list, "f"), "join");
	check(Find(list, "abc") && Find(list, "abc")->text_scale == 3 && Find(list, "abc")->text_height == 20, "scale of the flush");
	std::string longer(200, 'x');
	font.Out(0, 40, longer.c_str());
	font.Flush();
	check(list.count == 5 && strlen(list.cmd[4].text) == 127, "cut at 127");
	for (int i = 0; i < 600; ++i)
		font.Out(0, float(100 + i), "q");
	font.Flush();
	check(list.count == SLiveList::kMaxCmd && list.cut == 600 - (SLiveList::kMaxCmd - 5), "full list");
	const S2DList l = list.List();
	check(l.count == list.count && l.vertex_total == list.count && l.width == 1920 && l.height == 1080, "as S2DList");
}

static void test_position(SLiveList& list)
{
	SPositionValues v = {};
	v.actor = true;
	v.position[0] = 1.f;
	v.position[1] = -2.5f;
	v.position[2] = 3.f;
	v.yaw = OverlayDegrees(4.f);
	v.pitch = OverlayDegrees(-0.5f);
	list.Clear(1920, 1080);
	DrawPos(list, v, 10, 20);
	At(list, "pos: 1.000 -2.500 3.000", 10, 20, 0xFFFFFFFFu);
	At(list, "yaw: -130.817", 10, 40, 0xFFFFFFFFu);
	At(list, "pitch: -28.648", 10, 60, 0xFFFFFFFFu);
	At(list, "level: <not loaded>", 10, 80, 0xFFFFFFFFu);
	v.actor = false;
	v.level = "l01_escape";
	list.Clear(1920, 1080);
	DrawPos(list, v, 10, 20);
	check(Find(list, "pos: n/a") && Find(list, "yaw: n/a") && Find(list, "pitch: n/a") && Find(list, "level: l01_escape"),
		"without an actor");
}

// ---------------------------------------------------------------------------------------------
// Against the drawing as it was in SpeedrunTimer.cpp and Speedometer.cpp before it was moved (R8): the bodies of the
// old Render functions, operation for operation, over the same list font. Only the names of the font calls differ
// (CurrentHeight_, SizeOf_, SetAligment, OnRender and g_current_font_scale in the engine).
// ---------------------------------------------------------------------------------------------

#pragma float_control(precise, on, push)

namespace old {

static float measure_text_width(CListFont& font, const char* value)
{
	return font.SizeOf(value) * font.Scale().x;
}

static std::string build_time_width_sample(int precision, bool include_sign = false, bool include_parentheses = false)
{
	if (precision < 0)
		precision = 0;
	if (precision > 4)
		precision = 4;

	std::string result;
	if (include_sign)
		result += '+';
	result += "888:88";
	if (precision > 0) {
		result += '.';
		for (int i = 0; i < precision; ++i)
			result += '8';
	}
	if (include_parentheses)
		result = std::string("(") + result + ")";
	return result;
}

static void ApplyFontScale(CListFont& font, float old_di, float scale)
{
	font.SetHeightI(old_di * scale);
	font.SetInterval(scale, 1.0f);
	font.SetScale(scale, scale);
}

static void DrawPair(CListFont& font, float label_x, float value_x, float y, uint32_t label_color, uint32_t value_color,
	const char* label, const char* value)
{
	font.SetColor(label_color);
	font.Out(label_x, y, label);
	font.SetColor(value_color);
	font.Out(value_x, y, value);
}

static void OutRightAligned(CListFont& font, float right_x, float y, const char* value)
{
	const float width = font.SizeOf(value) * font.Scale().x;
	font.Out(right_x - width, y, value);
}

static void Panel(CListFont& font, const SFakePanel& p, const STimerLook& look)
{
	SSrmPrecise precise(true);
	const bool panel_counting = p.counting;
	const int precision = look.precision;

	const float old_height = font.GetHeight();
	const float old_di = (font.DeviceHeight() > 0) ? (old_height / float(font.DeviceHeight())) : old_height;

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
	font.Out(heading_center_x, y, "S.T.A.L.K.E.R.: Shadow of Chernobyl");
	y += font.CurrentHeight();
	font.Out(heading_center_x, y, p.category);
	y += font.CurrentHeight() * 1.25f;

	ApplyFontScale(font, old_di, base_scale * 1.1f);
	font.SetAlign(0);
	const float timer_region_left = x + panel_width * 0.5f;
	const float timer_region_right = panel_right_x;
	const float timer_label_gap = 14.0f * base_scale;
	const std::string timer_value_sample = build_time_width_sample(precision);
	const float timer_value_width = measure_text_width(font, timer_value_sample.c_str());
	float timer_label_width = 0.0f;
	if (look.real_time)
		timer_label_width = overlay_detail::Max(timer_label_width, measure_text_width(font, "RTA"));
	if (look.run_time)
		timer_label_width = overlay_detail::Max(timer_label_width, measure_text_width(font, "IGT"));
	if (look.map_time)
		timer_label_width = overlay_detail::Max(timer_label_width, measure_text_width(font, "Map"));
	timer_label_width = overlay_detail::Max(timer_label_width, measure_text_width(font, "Total"));
	const float timer_group_width = timer_label_width + timer_label_gap + timer_value_width;
	float timer_group_left = timer_region_left + (timer_region_right - timer_region_left - timer_group_width) * 0.5f;
	if (timer_group_left < timer_region_left)
		timer_group_left = timer_region_left;
	const float timer_group_right = timer_group_left + timer_group_width;
	const float timer_label_x = x;
	const float timer_value_slot_left = timer_group_right - timer_value_width;
	const float timer_value_slot_right = timer_group_right;
	const float timer_value_sample_width = overlay_detail::Max(timer_value_width, measure_text_width(font, "0:00"));
	float timer_value_left = timer_value_slot_left + (timer_value_slot_right - timer_value_slot_left - timer_value_sample_width) * 0.5f;
	if (timer_value_left < timer_value_slot_left)
		timer_value_left = timer_value_slot_left;
	if (look.real_time) {
		char buffer[64];
		const double rta_value = p.rta;
		FormatTime(rta_value, precision, buffer, sizeof(buffer));
		const uint32_t color = srm_row_idle(panel_counting, rta_value) ? look.real_idle : look.real_active;
		DrawPair(font, timer_label_x, timer_value_left, y, color, color, "RTA", buffer);
		y += font.CurrentHeight() * 0.9f;
	}
	if (look.run_time) {
		char buffer[64];
		const double run_value = p.igt;
		FormatTime(run_value, precision, buffer, sizeof(buffer));
		const uint32_t color = srm_row_idle(panel_counting, run_value) ? look.run_idle : look.run_active;
		DrawPair(font, timer_label_x, timer_value_left, y, color, color, "IGT", buffer);
		y += font.CurrentHeight() * 0.9f;
	}
	if (look.map_time) {
		char buffer[64];
		const double map_value = p.map;
		FormatTime(map_value, precision, buffer, sizeof(buffer));
		const uint32_t color = srm_row_idle(panel_counting, map_value) ? look.map_idle : look.map_active;
		DrawPair(font, timer_label_x, timer_value_left, y, color, color, "Map", buffer);
		y += font.CurrentHeight() * 0.9f;
	}

	ApplyFontScale(font, old_di, base_scale);
	y += font.CurrentHeight() * 0.35f;
	const float split_column_gap = 12.0f * base_scale;
	const std::string split_time_sample = build_time_width_sample(precision);
	const std::string split_delta_sample = build_time_width_sample(precision, true, true);
	const float split_time_width = measure_text_width(font, split_time_sample.c_str());
	const float split_delta_width = measure_text_width(font, split_delta_sample.c_str());
	const float time_column_x = panel_right_x;
	const float split_columns_left = time_column_x - split_time_width - split_column_gap - split_delta_width;
	const float delta_column_x = split_columns_left + split_delta_width;

	if (look.splits) {
		const uint32_t split_window_size = 10;
		uint32_t window_start = 0;
		const uint32_t completed_count = p.done;
		if (completed_count >= split_window_size)
			window_start = completed_count - split_window_size + 1;

		const uint32_t count = uint32_t(p.rows.size());
		const uint32_t window_end = window_start + split_window_size < count ? window_start + split_window_size : count;
		for (uint32_t i = window_start; i < window_end; ++i) {
			const SRow& definition = p.rows[i];
			char time_buffer[64] = { 0 };
			char delta_buffer[64] = { 0 };
			uint32_t delta_color = look.splits_times;
			bool draw_delta = false;

			if (i < completed_count) {
				if (definition.state == SPS_SKIPPED) {
					strcpy(time_buffer, " - ");
				} else {
					double display_time = definition.time;
					if (!look.splits_absolute) {
						display_time -= (i == 0) ? 0.0 : p.rows[i - 1].time;
					}
					FormatTime(display_time, precision, time_buffer, sizeof(time_buffer));

					if (definition.has_ref) {
						double comparison_time = definition.ref;
						if (look.splits_absolute) {
							comparison_time = 0.0;
							for (uint32_t j = 0; j <= i && j < count; ++j)
								if (p.rows[j].has_ref)
									comparison_time += p.rows[j].ref;
						}
						FormatDelta(display_time - comparison_time, precision, delta_buffer, sizeof(delta_buffer));
						delta_color = (display_time <= comparison_time) ? 0xFF00FF00u : 0xFFFF0000u;
						draw_delta = true;
					}
				}
			} else if (definition.has_ref) {
				FormatTime(definition.ref, precision, time_buffer, sizeof(time_buffer));
			} else {
				strcpy(time_buffer, definition.ref_text);
			}

			font.SetColor(look.splits_maps);
			font.Out(x, y, definition.name);
			font.SetColor(look.splits_times);
			OutRightAligned(font, time_column_x, y, time_buffer);
			if (draw_delta) {
				font.SetColor(delta_color);
				char delta_display[96];
				sprintf(delta_display, "(%s)", delta_buffer);
				OutRightAligned(font, delta_column_x, y, delta_display);
			}
			y += font.CurrentHeight();
		}
	}

	y += font.CurrentHeight() * 0.35f;
	char buffer[64] = { 0 };
	if (p.show_total)
		FormatTime(p.total, precision, buffer, sizeof(buffer));
	DrawPair(font, timer_label_x, timer_value_left, y, look.total_label, look.total_time, "Total", buffer);

	font.Flush();
}

static void draw_line_scaled(CListFont& font, bool draw_labels, const char* label, double value, float scale_mul,
	float x, float y)
{
	char buf[128];
	if (draw_labels)
		(void)sprintf(buf, "%s %.3f", label, value);
	else
		(void)sprintf(buf, "%.3f", value);

	float curx = x;
	for (int i = 0; buf[i]; ++i) {
		const char one[2] = { buf[i], 0 };
		font.Out(curx, y, one);
		float adv = font.SizeOf(buf[i]) * scale_mul;
		curx += adv;
	}
}

static void Speed(CListFont& font, const double (&value)[SL_COUNT], const SSpeedLook& look)
{
	static const char* const labels[SL_COUNT] = { "ups:\t", "accl:\t", "jerk:\t", "vups:\t", "avg:\t", "dist:\t", "max:\t",
		"jmax:\t", "gap:\t", "javg:\t" };
	float oldFCH = font.GetHeight();
	float oldDI = (font.DeviceHeight() > 0) ? (oldFCH / float(font.DeviceHeight())) : oldFCH;
	const float default_size = 2.0f;
	float user_size = look.size;
	if (user_size < 0.0001f) user_size = default_size;
	float scale_mul = user_size / default_size;

	float newDI = oldDI * scale_mul;
	font.SetHeightI(newDI);
	font.SetInterval(scale_mul, scale_mul);
	font.SetScale(scale_mul, scale_mul);

	font.SetColor(0xFFFFFFFF);
	font.SetAlign(0);

	float cur_x = float(look.x);
	float cur_y = float(look.y);
	float line_h = font.CurrentHeight();

	for (int i = 0; i < SL_COUNT; ++i) {
		if (look.line[i]) {
			draw_line_scaled(font, look.labels, labels[i], value[i], scale_mul, cur_x, cur_y);
			cur_y += line_h;
		}
	}
	font.Flush();
}

}	// namespace old

#pragma float_control(pop)

static void test_against_old(SLiveList& a, SLiveList& b)
{
	std::mt19937 rng(5);
	const auto unit = [&rng]() { return double(rng() % 1000001) / 1000000.0; };
	STable table = g_table;
	int panels = 0, speeds = 0, long_runs = 0;
	for (int round = 0; round < 20000; ++round) {
		// Glyphs and lines of odd sizes, so that the places are no round numbers.
		for (int i = 0; i < 256; ++i)
			table.t[kFontTableHead + 3 * i + 2] = float(3 + rng() % 20) + float(unit());
		const float height = float(8 + unit() * 40);
		const uint16_t device = uint16_t(600 + rng() % 1600);

		SFakePanel p;
		std::vector<std::string> names;
		const uint32_t count = rng() % 100;
		for (uint32_t i = 0; i < count; ++i)
			names.push_back("split " + std::to_string(i));
		double t = 0;
		for (uint32_t i = 0; i < count; ++i) {
			t += unit() * 200;
			p.rows.push_back({ names[i].c_str(), "-:--", rng() % 4 != 0, unit() * 150, rng() % 8 ? SPS_DONE : SPS_SKIPPED,
				true, t });
		}
		p.done = count ? rng() % (count + 1) : 0;
		long_runs += p.done > kOverlayMaxSplits;
		p.rta = unit() * 5000;
		p.igt = rng() % 4 ? unit() * 5000 : 0;
		p.map = unit() * 100;
		p.total = unit() * 5000;
		p.counting = rng() % 2 != 0;
		p.show_total = rng() % 2 != 0;

		STimerLook look = TimerLook();
		look.real_time = rng() % 4 != 0;
		look.run_time = rng() % 4 != 0;
		look.map_time = rng() % 4 != 0;
		look.splits = rng() % 4 != 0;
		look.splits_absolute = rng() % 2 != 0;
		look.precision = int(rng() % 8) - 1;
		look.x = int(rng() % 500) - 50;
		look.y = int(rng() % 500) - 50;
		look.size = rng() % 5 ? float(unit() * 3) : 0.f;

		a.Clear(1920, device);
		b.Clear(1920, device);
		{
			CListFont fa(a), fb(b);
			fa.Begin(0, 11, table.t, 7, height);
			fb.Begin(0, 11, table.t, 7, height);
			float x, right, y;
			DrawTimerPanel(fa, p, look, x, right, y);
			old::Panel(fb, p, look);
		}
		const bool same_panel = a.count == b.count && !memcmp(a.cmd, b.cmd, a.count * sizeof(S2DCmd)) &&
			!memcmp(a.vtx, b.vtx, a.count * sizeof(S2DVertex)) && !memcmp(a.table[0], b.table[0], sizeof(a.table[0]));
		if (!check(same_panel, "the panel as before, round " + std::to_string(round)))
			return;
		++panels;

		SSpeedLook speed = SpeedLook();
		speed.labels = rng() % 2 != 0;
		for (int i = 0; i < SL_COUNT; ++i)
			speed.line[i] = rng() % 3 != 0;
		speed.x = int(rng() % 1000);
		speed.y = int(rng() % 1000);
		speed.size = rng() % 5 ? float(unit() * 6) : 0.f;
		double value[SL_COUNT];
		for (int i = 0; i < SL_COUNT; ++i)
			value[i] = (unit() - 0.5) * 200;
		a.Clear(1920, device);
		b.Clear(1920, device);
		{
			CListFont fa(a), fb(b);
			fa.Begin(1, 12, table.t, 7, height);
			fb.Begin(1, 12, table.t, 7, height);
			const char* none[SL_COUNT] = {};
			DrawSpeedometer(fa, value, none, speed);
			old::Speed(fb, value, speed);
		}
		if (!check(a.count == b.count && !memcmp(a.cmd, b.cmd, a.count * sizeof(S2DCmd)) &&
			!memcmp(a.vtx, b.vtx, a.count * sizeof(S2DVertex)), "the speedometer as before, round " + std::to_string(round)))
			return;
		++speeds;
	}
	check(long_runs > 100, "runs of more than 64 splits");
	printf("  %d panels and %d speedometers as before, %d with more than %d splits made\n", panels, speeds, long_runs,
		int(kOverlayMaxSplits));
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	std::unique_ptr<SLiveList> list(new SLiveList);
	test_panel(*list);
	test_unknown(*list);
	test_window_and_precision(*list);
	test_speed_and_join(*list);
	test_position(*list);
	std::unique_ptr<SLiveList> other(new SLiveList);
	test_against_old(*list, *other);
	printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "passed", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
