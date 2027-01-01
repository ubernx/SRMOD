// Preview page "widgets": every widget of TasUiWidgets.h in its states (normal, under the pointer,
// pressed, disabled, selected, focused with the caret), on glass over a picture of the world.
//
// Every sample runs in a context of its own with synthetic input: a few frames that put the
// pointer over it, press it, double-click it or type into it. Its lists are then drawn over the
// picture, Draw() first and Overlay() after it.
#define _CRT_SECURE_NO_WARNINGS
#include <string>
#include <vector>
#include "../tas_ui_preview.h"
#include "../tas_ui_soft.h"
#include "ui/TasUiWidgets.h"

using namespace tas_preview;

namespace {

enum EState { eNormal = 0, eHot, ePressed, eDouble, eClickType, eDrag };

struct SStage
{
	SCanvas* c;
	SInput Input(float x, float y, double time) const
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.mouse_x = x; in.mouse_y = y; in.mouse_valid = true; in.time = time;
		in.screen_w = (float)c->width; in.screen_h = (float)c->height; in.scale = c->scale;
		return in;
	}
	void Show(CContext& context) const
	{
		SoftDraw(context.Draw(), *c->atlas, c->width, c->height, c->pixels);
		SoftDraw(context.Overlay(), *c->atlas, c->width, c->height, c->pixels);
	}
	// Runs the frames of a state with the pointer at (x, y) and draws the last one. typed is the
	// text of a last frame for eDouble and eClickType; drag_dx moves the pointer for eDrag.
	template <class F> void Run(EState state, float x, float y, F draw, const char* typed = 0, float drag_dx = 0) const
	{
		CContext context;
		std::vector<SInput> frames;
		SInput in = Input(x, y, 10);
		if (state == eNormal) in.mouse_valid = false;
		frames.push_back(in);
		in.time = 11; frames.push_back(in);                        // hover and tooltips have settled
		if (state == ePressed) { in.time = 12; in.down[0] = in.pressed[0] = true; frames.push_back(in); in.pressed[0] = false; in.time = 13; frames.push_back(in); }
		if (state == eDrag)
		{
			in.time = 12; in.down[0] = in.pressed[0] = true; frames.push_back(in); in.pressed[0] = false;
			in.time = 13; in.mouse_x = x + drag_dx; frames.push_back(in);
		}
		if (state == eDouble || state == eClickType)
		{
			in.time = 12; in.down[0] = in.pressed[0] = true; frames.push_back(in);
			in.time = 12.1; in.down[0] = in.pressed[0] = false; in.released[0] = true; frames.push_back(in); in.released[0] = false;
			if (state == eDouble)
			{
				in.time = 12.2; in.down[0] = in.pressed[0] = true; in.double_click = true; frames.push_back(in);
				in.time = 12.3; in.down[0] = in.pressed[0] = in.double_click = false; in.released[0] = true; frames.push_back(in); in.released[0] = false;
			}
			if (typed)
			{
				in.time = 13;
				size_t n = 0;
				for (; typed[n] && n + 1 < sizeof(in.text); ++n) in.text[n] = typed[n];
				in.text[n] = 0;
				frames.push_back(in);
				in.text[0] = 0;
			}
			in.time += 0.1; frames.push_back(in);                    // the caret is lit 0.1 s after the last key
		}
		for (size_t i = 0; i < frames.size(); ++i)
		{
			context.BeginFrame(frames[i], c->atlas);
			draw(context);
			Tooltips(context);
			context.EndFrame();
		}
		Show(context);
	}
};

const Color kWorldSky = 0xFF1C2229, kWorldSkyLow = 0xFF2A323B, kWorldGround = 0xFF262B27, kWorldLine = 0xFF313832, kWorldWall = 0xFF2E343B, kWorldWallDark = 0xFF252A30;

// The world behind the glass, after the mockup: sky, ground with lines to the horizon, buildings and a trail.
void DrawWorld(SCanvas& c)
{
	CDrawList& d = c.list;
	const float w = (float)c.width, h = (float)c.height, horizon = c.P(430);
	for (int i = 0; i < 43; ++i)
		d.Rect(MakeRect(0, c.P(i * 10.f), w, c.P((i + 1) * 10.f) - c.P(i * 10.f)), Mix(kWorldSky, kWorldSkyLow, i / 42.f));
	d.Rect(MakeRect(0, horizon, w, h - horizon), kWorldGround);
	static const float rows[4] = { 470, 530, 620, 760 };
	for (int i = 0; i < 4; ++i) d.Line(0, c.P(rows[i]), w, c.P(rows[i]), 1, kWorldLine);
	static const float feet[6] = { -600, 120, 700, 1220, 1800, 2520 };
	for (int i = 0; i < 6; ++i) d.Line(c.P(960), horizon, c.P(feet[i]), h, c.W(1.5f), kWorldLine);
	const float wall[8] = { c.P(300), c.P(250), c.P(470), c.P(270), c.P(470), c.P(560), c.P(300), c.P(600) };
	d.ConvexFill(wall, 4, kWorldWall);
	const float side[8] = { c.P(470), c.P(270), c.P(560), c.P(262), c.P(560), c.P(520), c.P(470), c.P(560) };
	d.ConvexFill(side, 4, kWorldWallDark);
	const float far_wall[8] = { c.P(1500), c.P(300), c.P(1640), c.P(290), c.P(1640), c.P(470), c.P(1500), c.P(480) };
	d.ConvexFill(far_wall, 4, kWorldWall);
	static const float path[] = { 520, 762, 640, 702, 760, 642, 860, 602, 930, 540, 1000, 562, 1100, 528, 1170, 470, 1235, 490, 1470, 440 };
	std::vector<float> xy(20);
	for (int i = 0; i < 20; ++i) xy[i] = c.P(path[i]);
	d.Polyline(&xy[0], 4, c.W(5), SpeedColor(3), false);
	d.Polyline(&xy[6], 7, c.W(4), SpeedColor(12), false);
}

}   // namespace

TAS_PREVIEW_PAGE(widgets)
{
	DrawWorld(c);
	SoftRender(c.list, *c.atlas, c.width, c.height, kBackdropNone, c.pixels);
	SStage stage = { &c };

	// The glass and the static text of the page: one context, nothing under the pointer.
	CContext base;
	base.BeginFrame(stage.Input(0, 0, 10), c.atlas);
	const SRect left = c.Box(24, 24, 1000, 1032), right = c.Box(1048, 24, 848, 1032);
	Panel(base, left);
	Panel(base, right);

	// The state columns of the left panel.
	const float name_x = 40, first_x = 196, column_w = 136, row_h = 62, top = 84;
	static const char* const column[6] = { "normal", "hot", "pressed", "disabled", "selected", "focused" };
	Caption(base, c.Box(name_x, 36, 300, 24), "Widgets in their states");
	for (int i = 0; i < 6; ++i) Caption(base, c.Box(first_x + i * column_w, 60, column_w - 8, 20), column[i]);
	static const char* const row_name[14] = { "Button", "Button, fill", "ToggleButton", "IconButton", "IconButton, fill", "Chip", "Chip, icon",
	                                          "RemovableChip", "NumberField", "NumberField, caption", "TextField", "Label", "Caption", "Separator" };
	for (int i = 0; i < 14; ++i) Label(base, c.Box(name_x, top + i * row_h, first_x - name_x - 12, 32), eFontSmall, kTextDim, row_name[i]);
	// Label, Caption and Separator have no states: what they do with text that does not fit.
	{
		const float y = top + 11 * row_h;
		Label(base, c.Box(first_x, y, 270, 32), eFontBody, kText, "Body text, left");
		Label(base, c.Box(first_x + 2 * column_w, y, 270, 32), eFontBody, kText, "A label far too long for its box is cut with an ellipsis");
		Label(base, c.Box(first_x + 4 * column_w, y, 2 * column_w - 8, 32), eFontTitle, kAccentText, "Gate 3", 0);
		Caption(base, c.Box(first_x, y + row_h, 2 * column_w - 8, 32), "When it triggers");
		Caption(base, c.Box(first_x + 2 * column_w, y + row_h, 2 * column_w - 8, 32), "\xc5\xf9\xb8 \xf0\xe0\xe7");     // Windows-1251, upper-cased
		Separator(base, c.Box(first_x, y + 2 * row_h, 4 * column_w - 8, 32));
		Separator(base, c.Box(first_x + 4 * column_w + 60, y + 2 * row_h - 8, 8, 48));
	}

	// The right panel's headings.
	const float rx = 1064;
	Caption(base, c.Box(rx, 36, 300, 24), "Tabs and segments");
	Caption(base, c.Box(rx, 244, 300, 24), "Dial: normal, hot, dragged");
	Caption(base, c.Box(rx, 446, 400, 24), "ListRow in a scroll region");
	Caption(base, c.Box(rx + 420, 446, 400, 24), "Menu, toasts, tooltip");
	base.EndFrame();
	stage.Show(base);

	// Cells of the left panel: column i of row j.
	struct SCell { const SCanvas* c; float first_x, column_w, row_h, top;
		SRect At(int i, int j, float w = 120, float h = 32) const { return c->Box(first_x + i * column_w, top + j * row_h + (32 - h) * 0.5f, w, h); } };
	const SCell cell = { &c, first_x, column_w, row_h, top };
	#define MID_X(r) (((r).x0 + (r).x1) * 0.5f)
	#define MID_Y(r) (((r).y0 + (r).y1) * 0.5f)

	// Buttons.
	for (int i = 0; i < 4; ++i)
	{
		const SRect r = cell.At(i, 0);
		const EState state = i == 1 ? eHot : (i == 2 ? ePressed : eNormal);
		stage.Run(state, MID_X(r), MID_Y(r), [&](CContext& x) { Button(x, r, "Save", kWidget, kText, i != 3); });
		const SRect f = cell.At(i, 1);
		stage.Run(state, MID_X(f), MID_Y(f), [&](CContext& x) { Button(x, f, "Live run", kVerified, kOnAccent, i != 3); });
	}
	{
		static const EState state[4] = { eNormal, eHot, eNormal, eHot };
		for (int i = 0; i < 4; ++i)
		{
			const SRect r = cell.At(i < 2 ? i : i + 2, 2);
			stage.Run(state[i], MID_X(r), MID_Y(r), [&](CContext& x) { ToggleButton(x, r, "Autosprint", i >= 2, kCatKeys); });
		}
	}
	// Icon buttons: a transport button of 44 and the play disc.
	for (int i = 0; i < 4; ++i)
	{
		const EState state = i == 1 ? eHot : (i == 2 ? ePressed : eNormal);
		const SRect r = cell.At(i, 3, 44, 44);
		stage.Run(state, MID_X(r), MID_Y(r), [&](CContext& x) { IconButton(x, r, eIconStepForward, i == 1 ? "Step forward" : 0, kText, i != 3); });
		const SRect p = cell.At(i, 4, 44, 44);
		stage.Run(state, MID_X(p), MID_Y(p), [&](CContext& x) { IconButton(x, p, eIconPlay, 0, kOnAccent, i != 3, kAccent); });
	}
	// Chips.
	for (int i = 0; i < 5; ++i)
	{
		if (i == 3) continue;
		const EState state = i == 1 ? eHot : (i == 2 ? ePressed : eNormal);
		const SRect r = cell.At(i, 5, 104, 28);
		stage.Run(state, MID_X(r), MID_Y(r), [&](CContext& x) { Chip(x, r, "hold W", kCatKeys, i == 4); });
		const SRect s = cell.At(i, 6, 132, 28);
		stage.Run(state, MID_X(s), MID_Y(s), [&](CContext& x) { Chip(x, s, "PREDICTED", kAccent, i == 4, eIconCheck); });
	}
	{
		const SRect a = cell.At(0, 7, 124, 28), b = cell.At(1, 7, 124, 28), d = cell.At(2, 7, 124, 28);
		bool remove = false;
		stage.Run(eNormal, 0, 0, [&](CContext& x) { RemovableChip(x, a, "yaw -35.0", kCatLook, remove); });
		stage.Run(eHot, b.x0 + c.P(30), MID_Y(b), [&](CContext& x) { RemovableChip(x, b, "yaw -35.0", kCatLook, remove); });
		stage.Run(eHot, d.x1 - c.P(16), MID_Y(d), [&](CContext& x) { RemovableChip(x, d, "strafe jump right", kCatMacro, remove); });
	}
	// Number fields: normal, hot, dragged, (disabled has no field), focused all selected, focused while typing.
	{
		static const EState state[5] = { eNormal, eHot, eDrag, eDouble, eDouble };
		static const int col[5] = { 0, 1, 2, 4, 5 };
		for (int i = 0; i < 5; ++i)
		{
			const SRect r = cell.At(col[i], 8, 120, 30);
			float value = i == 4 ? 0 : 243.f;
			stage.Run(state[i], MID_X(r), MID_Y(r), [&](CContext& x) { float v = value; NumberField(x, r, "x", v, 0.1f, -10000, 10000, 3); }, i == 4 ? "-50.25" : 0, 24);
			const SRect s = cell.At(col[i], 9, 120, 30);
			stage.Run(state[i], MID_X(s), MID_Y(s), [&](CContext& x) { float v = 10; NumberField(x, s, "yaw", v, 0.1f, -180, 180, 1, "yaw"); }, i == 4 ? "-3" : 0, -36);
		}
	}
	// Text fields: empty with its placeholder, hot, a long value, focused with everything selected, focused while typing.
	{
		static const EState state[5] = { eNormal, eHot, eNormal, eClickType, eClickType };
		static const int col[5] = { 0, 1, 2, 4, 5 };
		for (int i = 0; i < 5; ++i)
		{
			const SRect r = cell.At(col[i], 10, 120, 30);
			std::string value = i == 0 ? "" : (i == 2 ? "bar_route_a_with_a_long_name" : "bar_route_a");
			stage.Run(state[i], MID_X(r), MID_Y(r), [&](CContext& x) { std::string v = value; TextField(x, r, "name", v, 40, "script name"); }, i == 4 ? "l05_bar" : 0);
		}
	}

	// Right panel: tabs and segments.
	{
		static const char* const tabs[6] = { "Triggers", "Keys", "Look", "Pulses", "Macros", "Console" };
		static const Color tint[6] = { kCatTrigger, kCatKeys, kCatLook, kCatPulse, kCatMacro, kCatConsole };
		const SRect t = c.Box(rx, 68, 800, 24);
		const float keys_x = t.x0 + c.P(4) + Snap(c.atlas->font[eFontSmall].glyph['T'].advance) + c.P(90);          // over "Keys"
		stage.Run(eHot, keys_x, MID_Y(t), [&](CContext& x) { int s = 0; Tabs(x, t, tabs, tint, 6, s); });
		const SRect t2 = c.Box(rx, 104, 800, 24);
		stage.Run(eNormal, 0, 0, [&](CContext& x) { int s = 4; Tabs(x, t2, tabs, tint, 6, s); });
		static const char* const bot[4] = { "Off", "Auto", "Left", "Right" };
		const SRect s1 = c.Box(rx, 148, 240, 30), s2 = c.Box(rx + 264, 148, 240, 30), s3 = c.Box(rx + 528, 148, 240, 30);
		stage.Run(eNormal, 0, 0, [&](CContext& x) { int s = 3; Segmented(x, s1, bot, 4, s, kCatMacro); });
		stage.Run(eHot, s2.x0 + c.P(90), MID_Y(s2), [&](CContext& x) { int s = 3; Segmented(x, s2, bot, 4, s, kCatMacro); });
		stage.Run(eHot, s3.x0 + c.P(30), MID_Y(s3), [&](CContext& x) { int s = 0; Segmented(x, s3, bot, 4, s, kAccent); });
		static const char* const two[2] = { "Steps", "Milliseconds" };
		const SRect s4 = c.Box(rx, 192, 240, 30);
		stage.Run(eNormal, 0, 0, [&](CContext& x) { int s = 1; Segmented(x, s4, two, 2, s, kCatTrigger); });
	}
	// Dials.
	{
		for (int i = 0; i < 3; ++i)
		{
			const SRect r = c.Box(rx + i * 170, 276, 132, 132);
			const float angle = i == 2 ? 0.9f : -0.61f;
			const float px = MID_X(r) + sinf(angle) * c.P(56), py = MID_Y(r) - cosf(angle) * c.P(56);
			bool dragging = false;
			stage.Run(i == 0 ? eNormal : (i == 1 ? eHot : eDrag), px, py, [&](CContext& x) { float deg = -35; Dial(x, r, "yaw", deg, kCatLook, 5.f, dragging); });
		}
	}
	// A list of outline rows in a scroll region that has scrolled; one row selected, one hot.
	{
		const SRect area = c.Box(rx, 478, 392, 296);
		static const char* const title[9] = { "Start", "Gate", "Jump", "Gate", "Strafe jump", "Strafe jump", "Timer 100 steps", "Gate", "Finish" };
		static const char* const tick[9] = { "0", "118", "131", "402", "418", "655", "790", "812", "905" };
		static const Color dot[9] = { kStart, kCatTrigger, kCatMacro, kCatTrigger, kCatMacro, kCatMacro, kCatTrigger, kCatTrigger, kCatLook };
		auto list = [&](CContext& x)
		{
			x.Draw().RoundRect(area, x.Px(kRadiusField), kFieldFill);
			float scroll = 0;
			const float row = x.Px(kRowH);
			if (BeginScroll(x, Inset(area, x.Px(4)), "outline", row * 9, scroll))
			{
				for (int i = 0; i < 9; ++i)
				{
					SRect r = MakeRect(area.x0 + x.Px(4), area.y0 + x.Px(4) + row * i - scroll, Width(area) - x.Px(18), row);
					bool twice = false;
					ListRow(x, r, x.MakeId("row", i), i == 3, twice);
					x.Draw().Circle(r.x0 + x.Px(13), MID_Y(r), x.Px(5), dot[i]);
					const char index[2] = { (char)('0' + i), 0 };
					Label(x, MakeRect(r.x0 + x.Px(28), r.y0, x.Px(18), Height(r)), eFontSmall, i == 3 ? kAccentText : kTextDim, index);
					Label(x, MakeRect(r.x0 + x.Px(46), r.y0, Width(r) - x.Px(100), Height(r)), eFontBody, kText, title[i]);
					Label(x, MakeRect(r.x1 - x.Px(60), r.y0, x.Px(52), Height(r)), eFontSmall, i == 3 ? kAccentText : kTextDim, tick[i], 1);
				}
			}
			EndScroll(x);
			x.Draw().RoundRectLine(area, x.Px(kRadiusField), 1, kFieldLine);
		};
		// Scroll first: two frames with the wheel, then the pointer rests on row 5.
		CContext context;
		const float px = MID_X(area), py = area.y0 + c.P(4) + c.P(kRowH) * 4.5f - c.P(70);
		for (int f = 0; f < 4; ++f)
		{
			SInput in = stage.Input(px, py, 10 + f);
			if (f == 0) in.wheel = -1;
			if (f == 1) in.wheel = -0.5f;
			context.BeginFrame(in, c.atlas); list(context); context.EndFrame();
		}
		stage.Show(context);
	}
	// A menu with the pointer on its second item, toasts, and a tooltip.
	{
		static const char* const items[5] = { "Copy", "Paste after", "Duplicate", "Convert to timer", "Delete" };
		const float mx = c.P(rx + 420), my = c.P(478);
		const float px = mx + c.P(60), py = my + c.P(4) + c.P(kMenuRowH) * 1.5f;
		stage.Run(eHot, px, py, [&](CContext& x) { bool open = true; Menu(x, "node", mx, my, items, 5, open); });
		std::vector<std::string> texts; std::vector<Color> dots; std::vector<double> started;        // both settled at the page's last frame (11 s)
		texts.push_back("Saved bar_route_a.ltx"); dots.push_back(kAccent); started.push_back(9.5);
		texts.push_back("Path updated from tick 402 in 0.21 s"); dots.push_back(kAccent); started.push_back(10);
		const SRect toasts = c.Box(rx + 420, 678, 400, 120);
		stage.Run(eNormal, 0, 0, [&](CContext& x) { Toasts(x, toasts, texts, dots, started); });
		const SRect undo = c.Box(rx + 440, 830, 44, 44);
		stage.Run(eHot, MID_X(undo), MID_Y(undo), [&](CContext& x) { IconButton(x, undo, eIconUndo, "Undo  Ctrl+Z"); });
	}
	#undef MID_X
	#undef MID_Y
}
