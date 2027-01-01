// Preview page "primitives": every call of the draw list, the icons, the fonts, glass over a backdrop.
#include "../tas_ui_preview.h"

using namespace tas_preview;

static const char* const kPangram = "The quick brown fox jumps over the lazy dog";
static const char* const kDigits = "0123456789  +-.,:;%/()  tick 412 \xB7 4.120 s  -35.0\xB0";
// Windows-1251: a Russian pangram, and a part of it that is short enough for the big font.
static const char* const kCyrillic = "\xD1\xFA\xE5\xF8\xFC \xE6\xE5 \xE5\xF9\xB8 \xFD\xF2\xE8\xF5 \xEC\xFF\xE3\xEA\xE8\xF5 \xF4\xF0\xE0\xED\xF6\xF3\xE7\xF1\xEA\xE8\xF5 \xE1\xF3\xEB\xEE\xEA, \xE4\xE0 \xE2\xFB\xEF\xE5\xE9 \xF7\xE0\xFE";
static const char* const kCyrillicShort = "\xD1\xFA\xE5\xF8\xFC \xE5\xF9\xB8 \xFD\xF2\xE8\xF5 \xEC\xFF\xE3\xEA\xE8\xF5 \xF4\xF0\xE0\xED\xF6\xF3\xE7\xF1\xEA\xE8\xF5 \xE1\xF3\xEB\xEE\xEA";

static const char* const kIconNames[eIconCount] = {
	"ToStart", "StepBack", "Play", "Pause", "StepForward", "ToEnd", "Undo", "Redo", "Menu", "Check", "Warning", "Error",
	"Gate", "TimerSteps", "TimerMs", "Airborne", "Ground", "LoadingStage", "Key", "Look", "Pulse", "Jump", "StrafeLeft",
	"StrafeRight", "Include", "Console", "Lock", "Camera", "Snap", "Save", "Live", "Close", "Plus", "Minus", "Text" };

static void DrawFonts(SCanvas& c, const SRect& panel)
{
	CDrawList& d = c.list;
	Glass(c, panel);
	const float left = panel.x0 + c.P(16), text_x = panel.x0 + c.P(64);
	Caption(c, left, panel.y0 + c.P(14), "FONTS   SEGOE UI SEMIBOLD, GREY LEVELS, ONE TEXEL PER PIXEL");
	float y = panel.y0 + c.P(46);
	static const char* const label[eFontCount] = { "13 px", "15 px", "18 px", "24 px" };
	for (int f = 0; f < eFontCount; ++f)
	{
		EFont font = (EFont)f;
		float line = d.LineHeight(font);
		SRect tag = { left, y, text_x, y + line };
		d.TextIn(eFontSmall, tag, -1, 0, kTextDim, label[f]);
		d.Text(font, text_x, y, kText, kPangram); y += line;
		d.Text(font, text_x, y, kText, kDigits); y += line;
		d.Text(font, text_x, y, kText, f == eFontBig ? kCyrillicShort : kCyrillic); y += line + c.P(10);
	}
	// Three sizes on one base line, as the top bar sets its read-outs.
	y += c.P(6);
	float baseline = y + c.atlas->font[eFontTitle].ascent;
	float x = OnBaseline(c, eFontTitle, left, baseline, kText, "bar_route_a") + c.P(10);
	x = OnBaseline(c, eFontSmall, x, baseline, kTextDim, "l05_bar") + c.P(10);
	d.Circle(x + c.P(4), baseline - c.P(5), c.P(4), kCatKeys);
	x += c.P(44);
	x = OnBaseline(c, eFontTitle, x, baseline, kText, "tick 412") + c.P(10);
	x = OnBaseline(c, eFontBody, x, baseline, kTextDim, "4.120 s") + c.P(10);
	OnBaseline(c, eFontSmall, x, baseline, kTextDim, "10 ms tick \xB7 early start");
	y += d.LineHeight(eFontTitle) + c.P(14);
	// The colours of text.
	x = left;
	x = d.Text(eFontBody, x, y, kText, "primary") + c.P(20);
	x = d.Text(eFontBody, x, y, kTextDim, "secondary") + c.P(20);
	x = d.Text(eFontBody, x, y, kTextOff, "disabled") + c.P(20);
	x = d.Text(eFontBody, x, y, kAccentText, "accent") + c.P(20);
	float line = d.LineHeight(eFontBody);
	SRect chip = { x, y - c.P(3), x + c.P(96), y + line + c.P(3) };
	Pill(c, chip, kAccent, kOnAccent, "on accent", eFontBody);
}

static void DrawIcons(SCanvas& c, const SRect& panel)
{
	CDrawList& d = c.list;
	Glass(c, panel);
	Caption(c, panel.x0 + c.P(16), panel.y0 + c.P(14), "ICONS   AT 20, 24 AND 26 PX FROM ONE CELL OF 24");
	const int columns = 3, rows = (eIconCount + columns - 1) / columns;
	const float top = panel.y0 + c.P(42), cell_w = floorf((Width(panel) - c.P(32)) / columns), cell_h = floorf((panel.y1 - c.P(8) - top) / rows);
	for (int i = 0; i < eIconCount; ++i)
	{
		float x = panel.x0 + c.P(16) + (i / rows) * cell_w, y = top + (i % rows) * cell_h, mid = y + floorf(cell_h * 0.5f);
		d.Icon((EIcon)i, x + c.P(12), mid, c.P(20), kText);
		d.Icon((EIcon)i, x + c.P(44), mid, c.P(24), kText);              // the size of the cell: texel for pixel
		d.Icon((EIcon)i, x + c.P(78), mid, c.P(26), kText);
		SRect name = { x + c.P(102), y, x + cell_w, y + cell_h };
		d.TextIn(eFontSmall, name, -1, 0, kTextDim, kIconNames[i]);
	}
}

static void DrawShapes(SCanvas& c, const SRect& panel)
{
	CDrawList& d = c.list;
	const float pi = 3.14159265f;
	Glass(c, panel);
	const float left = panel.x0 + c.P(16);
	float y = panel.y0 + c.P(14);

	// Rect, RoundRect.
	Caption(c, left, y, "RECT   ROUNDRECT");
	y += c.P(26);
	{
		float x = left;
		const float w = c.P(56), h = c.P(36), gap = c.P(12);
		SRect r = { x, y, x + w, y + h };
		d.Rect(r, kAccent); r.x0 += w + gap; r.x1 += w + gap;
		d.Rect(r, kWidget); r.x0 += w + gap; r.x1 += w + gap;
		d.RoundRect(r, c.P(4), kCatKeys); r.x0 += w + gap; r.x1 += w + gap;
		d.RoundRect(r, c.P(8), kCatLook); r.x0 += w + gap; r.x1 += w + gap;
		r.x1 += c.P(24);
		d.RoundRect(r, h, kCatMacro);
		// As the mockup uses them: buttons and chips.
		x = r.x1 + c.P(28);
		SRect save = { x, y + c.P(2), x + c.P(64), y + c.P(34) };
		d.RoundRect(save, c.P(kRadiusWidget), kWidget); d.TextIn(eFontSmall, save, 0, 0, kText, "Save");
		SRect live = { save.x1 + gap, save.y0, save.x1 + gap + c.P(84), save.y1 };
		d.RoundRect(live, c.P(kRadiusWidget), kVerified); d.TextIn(eFontSmall, live, 0, 0, kOnAccent, "Live run");
	}
	y += c.P(48);
	{
		float x = left;
		SRect speed = { x, y, x + c.P(44), y + c.P(28) };
		Pill(c, speed, kWidget, kText, "1x");
		SRect status = { speed.x1 + c.P(12), y, speed.x1 + c.P(12 + 124), y + c.P(28) };
		d.RoundRect(status, Height(status) * 0.5f, WithAlpha(kAccent, 0.14f));
		d.Icon(eIconCheck, status.x0 + c.P(20), (status.y0 + status.y1) * 0.5f, c.P(16), kAccentText);
		SRect status_text = { status.x0 + c.P(34), status.y0, status.x1, status.y1 };
		d.TextIn(eFontSmall, status_text, -1, 0, kAccentText, "PREDICTED");
		x = status.x1 + c.P(12);
		static const char* const chip_text[3] = { "yaw -35.0", "hold W", "strafe jump right" };
		static const Color chip_tint[3] = { kCatLook, kCatKeys, kCatMacro };
		for (int i = 0; i < 3; ++i)
		{
			SRect chip = { x, y, x + d.TextWidth(eFontSmall, chip_text[i]) + c.P(24), y + c.P(28) };
			Pill(c, chip, WithAlpha(chip_tint[i], 0.20f), Mix(chip_tint[i], kWhite, 0.5f), chip_text[i]);
			x = chip.x1 + c.P(8);
		}
	}
	y += c.P(46);

	// RoundRectLine.
	Caption(c, left, y, "ROUNDRECTLINE   A BORDER INSIDE THE BOX");
	y += c.P(26);
	{
		float x = left;
		for (int i = 1; i <= 3; ++i)
		{
			SRect r = { x, y, x + c.P(56), y + c.P(36) };
			d.RoundRectLine(r, c.P(kRadiusWidget), (float)i, i == 1 ? kText : (i == 2 ? kAccent : kCatPulse));
			x = r.x1 + c.P(12);
		}
		SRect square = { x, y, x + c.P(56), y + c.P(36) };
		d.RoundRectLine(square, 0, 1, kTextDim);
		x = square.x1 + c.P(28);
		// A number field and a palette tile of the mockup.
		SRect field = { x, y + c.P(3), x + c.P(98), y + c.P(33) };
		Field(c, field);
		SRect field_text = { field.x0 + c.P(8), field.y0, field.x1 - c.P(8), field.y1 };
		d.TextIn(eFontSmall, field_text, -1, 0, kText, "243.000");
		SRect tile = { field.x1 + c.P(12), y - c.P(12), field.x1 + c.P(12 + 104), y + c.P(48) };
		d.RoundRect(tile, c.P(kRadiusWidget), WithAlpha(kCatTrigger, 0.12f)); d.RoundRectLine(tile, c.P(kRadiusWidget), 1, WithAlpha(kCatTrigger, 0.45f));
		d.Icon(eIconGate, (tile.x0 + tile.x1) * 0.5f, tile.y0 + c.P(22), c.P(kIconPx), kCatTrigger);
		SRect tile_text = { tile.x0, tile.y0 + c.P(36), tile.x1, tile.y1 - c.P(4) };
		d.TextIn(eFontSmall, tile_text, 0, 0, kText, "Gate");
	}
	y += c.P(64);

	// Line.
	Caption(c, left, y, "LINE   1, 2 AND 3 PX, ACROSS, UP AND AT EVERY ANGLE");
	y += c.P(26);
	{
		// Lines straight across and up are put on whole pixels by the draw list.
		float x = left;
		for (int i = 1; i <= 3; ++i)
		{
			float ly = y + c.P(6) + (i - 1) * c.P(12);
			d.Line(x, ly, x + c.P(110), ly, (float)i, kText);
			float lx = x + c.P(126) + (i - 1) * c.P(12);
			d.Line(lx, y, lx, y + c.P(64), (float)i, kText);
		}
		for (int w = 1; w <= 3; ++w)
		{
			float cx = left + c.P(230) + (w - 1) * c.P(132), cy = y + c.P(64), reach = c.P(62), hub = c.P(10);
			for (int i = 0; i <= 12; ++i)
			{
				float ca = cosf(pi * i / 12), sa = sinf(pi * i / 12);
				if (i % 6 == 0) { ca = Snap(ca); sa = Snap(sa); }             // exactly across or up
				d.Line(cx - ca * hub, cy - sa * hub, cx - ca * reach, cy - sa * reach, Snap(c.W((float)w)), i % 3 ? kText : kAccent);
			}
		}
	}
	y += c.P(84);

	// Polyline.
	Caption(c, left, y, "POLYLINE   OPEN AND CLOSED");
	y += c.P(26);
	{
		// The speed graph of the timeline: a filled area under a line.
		static const float graph[] = { 0, 56, 14, 30, 50, 22, 92, 20, 114, 14, 160, 18, 220, 20, 250, 12, 280, 0, 300, 6, 312, 18, 340, 10 };
		const int points = sizeof(graph) / sizeof(graph[0]) / 2;
		std::vector<float> xy(points * 2);
		for (int i = 0; i < points; ++i) { xy[i * 2] = left + c.P(graph[i * 2]); xy[i * 2 + 1] = y + c.P(graph[i * 2 + 1]); }
		for (int i = 0; i + 1 < points; ++i)
		{
			const float quad[8] = { xy[i * 2], xy[i * 2 + 1], xy[i * 2 + 2], xy[i * 2 + 3], xy[i * 2 + 2], y + c.P(60), xy[i * 2], y + c.P(60) };
			d.ConvexFill(quad, 4, WithAlpha(kSpeedSlow, 0.18f));
		}
		d.Polyline(&xy[0], points, c.W(2), SpeedColor(2.2f), false);
		// A gate: a closed outline around a see-through face.
		float gx = left + c.P(380), gy = y;
		const float gate[8] = { gx, gy + c.P(22), gx + c.P(46), gy, gx + c.P(46), gy + c.P(40), gx, gy + c.P(60) };
		d.ConvexFill(gate, 4, WithAlpha(kAccent, 0.26f));
		d.Polyline(gate, 4, c.W(3), kAccentHot, true);
		// A tick, and a zigzag with sharp corners.
		float tx = left + c.P(456);
		const float tick[6] = { tx, y + c.P(30), tx + c.P(14), y + c.P(44), tx + c.P(40), y + c.P(14) };
		d.Polyline(tick, 3, c.W(3), kVerified, false);
		float zx = left + c.P(516);
		const float zigzag[12] = { zx, y + c.P(56), zx + c.P(10), y + c.P(8), zx + c.P(20), y + c.P(56), zx + c.P(30), y + c.P(8), zx + c.P(40), y + c.P(56), zx + c.P(50), y + c.P(8) };
		d.Polyline(zigzag, 6, c.W(2), kWarning, false);
	}
	y += c.P(76);

	// Triangle, ConvexFill.
	Caption(c, left, y, "TRIANGLE   CONVEXFILL");
	y += c.P(26);
	{
		float x = left;
		d.Triangle(x, y, x + c.P(44), y + c.P(24), x, y + c.P(48), kText);
		x += c.P(64);
		d.Triangle(x + c.P(24), y, x + c.P(48), y + c.P(48), x, y + c.P(48), kWarning);
		x += c.P(68);
		d.Triangle(x, y + c.P(24), x + c.P(12), y + c.P(18), x + c.P(12), y + c.P(30), kAccent);      // a small arrow head
		d.Line(x + c.P(12), y + c.P(24), x + c.P(56), y + c.P(24), Snap(c.W(2)), kAccent);
		x += c.P(80);
		float hexagon[12];
		for (int i = 0; i < 6; ++i) { hexagon[i * 2] = x + c.P(26) + cosf(i * pi / 3) * c.P(26); hexagon[i * 2 + 1] = y + c.P(24) + sinf(i * pi / 3) * c.P(24); }
		d.ConvexFill(hexagon, 6, kCatPulse);
		x += c.P(72);
		const float sliver[6] = { x, y + c.P(44), x + c.P(120), y + c.P(30), x + c.P(120), y + c.P(36) };
		d.ConvexFill(sliver, 3, kCatMacro);
		const float needle[6] = { x, y + c.P(4), x + c.P(120), y + c.P(10), x, y + c.P(14) };
		d.ConvexFill(needle, 3, kCatLook);
	}
	y += c.P(66);

	// Circle, Ring.
	Caption(c, left, y, "CIRCLE   RING");
	y += c.P(26);
	{
		static const float radius[] = { 1.5f, 2, 3, 4, 5, 6, 8, 10, 13 };
		float x = left + c.P(4);
		for (int i = 0; i < 9; ++i)
		{
			float r = c.W(radius[i] * 2) * 0.5f;
			d.Circle(x + c.P(radius[i]), y + c.P(16), r, i == 6 ? kAccentHot : kText);
			x += c.P(radius[i] * 2 + 12);
		}
		x += c.P(8);
		for (int i = 1; i <= 4; ++i)
		{
			d.Ring(x + c.P(13), y + c.P(16), c.P(13), c.W((float)(i == 4 ? 6 : i)), i == 4 ? kCatKeys : kText);
			x += c.P(44);
		}
		// Node markers of the world layer.
		x += c.P(10);
		NodeDisc(c, x + c.P(16), y + c.P(16), kStart, "0", false);
		NodeDisc(c, x + c.P(60), y + c.P(16), kCatMacro, "2", false);
		NodeDisc(c, x + c.P(112), y + c.P(16), kAccentHot, "3", true);
	}
	y += c.P(58);

	// Arc.
	Caption(c, left, y, "ARC   CLOCKWISE FROM UP, ROUND ENDS");
	y += c.P(26);
	{
		float x = left + c.P(34);
		for (int i = 0; i < 4; ++i)
		{
			d.Ring(x, y + c.P(60), c.P(26), c.W(2 + i * 2.f), kWidget);
			d.Arc(x, y + c.P(60), c.P(26), 0, pi * (0.5f + 0.4f * i), c.W(2 + i * 2.f), i == 3 ? kVerified : kAccent);
			x += c.P(78);
		}
		// The yaw dial of the inspector at -35 degrees.
		float cx = x + c.P(96), cy = y + c.P(60), r = c.P(56), yaw = -35.f * pi / 180;
		d.Ring(cx, cy, r, c.W(10), kFieldLine);
		d.Arc(cx, cy, r, 0, yaw, c.W(10), kCatLook);
		d.Line(cx, cy, cx + sinf(yaw) * (r - c.P(6)), cy - cosf(yaw) * (r - c.P(6)), c.W(3), kCatLook);
		d.Circle(cx + sinf(yaw) * r, cy - cosf(yaw) * r, c.P(10), kOnAccent);
		d.Circle(cx + sinf(yaw) * r, cy - cosf(yaw) * r, c.P(8), kCatLook);
		SRect value = { cx - r, cy + c.P(2), cx + r, cy + c.P(34) };
		d.TextIn(eFontBig, value, 0, 0, kText, "-35.0");
	}
	y += c.P(136);

	// Icon.
	Caption(c, left, y, "ICON   ONE PICTURE AT 14 TO 48 PX, IN ANY COLOUR");
	y += c.P(24);
	{
		static const float size[6] = { 14, 16, 20, 24, 32, 48 };
		static const EIcon icon[3] = { eIconGate, eIconTimerSteps, eIconLook };
		static const Color tint[3] = { kCatTrigger, kCatKeys, kCatLook };
		float x = left;
		for (int k = 0; k < 3; ++k)
		{
			for (int i = 0; i < 6; ++i)
			{
				d.Icon(icon[k], x + c.P(size[i]) * 0.5f, y + c.P(26), c.P(size[i]), tint[k]);
				x += c.P(size[i] + 4);
			}
			x += c.P(12);
		}
	}
}

// Shadows are judged over the world, not over a panel.
static void DrawShadows(SCanvas& c, const SRect& area)
{
	CDrawList& d = c.list;
	CaptionOnWorld(c, area.x0, area.y0, "SHADOW   6, 12 AND 24 PX UNDER GLASS");
	static const char* const label[3] = { "6 px", "12 px", "24 px" };
	const float card_w = c.P(180), step = floorf((Width(area) - card_w) * 0.5f);
	for (int i = 0; i < 3; ++i)
	{
		SRect card = { area.x0 + i * step, area.y0 + c.P(40), area.x0 + i * step + card_w, area.y1 - c.P(8) };
		d.Shadow(card, c.P(kRadiusPanel), c.P(6.f * (1 << i)), kShadow);
		d.RoundRect(card, c.P(kRadiusPanel), kPanelFill);
		d.RoundRectLine(card, c.P(kRadiusPanel), 1, kPanelLine);
		d.TextIn(eFontTitle, card, 0, 0, kText, label[i]);
	}
}

static void DrawTextAndTheme(SCanvas& c, const SRect& panel)
{
	CDrawList& d = c.list;
	Glass(c, panel);
	const float left = panel.x0 + c.P(16), right = panel.x1 - c.P(16);
	float y = panel.y0 + c.P(14);

	Caption(c, left, y, "TEXTIN   NINE ANCHORS, AND TEXT THAT DOES NOT FIT");
	y += c.P(26);
	const float gap = c.P(8), cell_w = floorf((right - left - gap * 2) / 3), cell_h = c.P(46);
	for (int row = 0; row < 3; ++row)
		for (int column = 0; column < 3; ++column)
		{
			SRect box = { left + column * (cell_w + gap), y + row * (cell_h + gap), left + column * (cell_w + gap) + cell_w, y + row * (cell_h + gap) + cell_h };
			Field(c, box);
			d.TextIn(eFontBody, Inset(box, c.P(6)), column - 1, row - 1, kText, "Gate 3");
		}
	y += 3 * (cell_h + gap);
	{
		SRect box = { left, y, left + cell_w * 2 + gap, y + c.P(30) };
		Field(c, box);
		d.TextIn(eFontSmall, Inset(box, c.P(8)), -1, 0, kTextDim, "Drag an element into the world, onto the timeline or onto a node");
		SRect narrow = { box.x1 + gap, y, right, y + c.P(30) };
		Field(c, narrow);
		d.TextIn(eFontSmall, Inset(narrow, c.P(8)), 1, 0, kText, "x  -1234567890.123456789012345");
	}
	y += c.P(48);

	Caption(c, left, y, "PUSHCLIP   A LIST THAT HAS SCROLLED, LONG TEXT CUT AT ITS COLUMN");
	y += c.P(26);
	{
		SRect window = { left, y, right, y + c.P(142) };
		d.RoundRect(window, c.P(kRadiusField), kFieldFill);
		d.PushClip(window);
		const float row_h = c.P(44), first = window.y0 - c.P(20);
		static const Color dot[5] = { kStart, kCatTrigger, kCatMacro, kCatTrigger, kCatMacro };
		static const char* const index[5] = { "0", "1", "2", "3", "4" };
		static const char* const title[5] = { "Start", "Gate", "Jump", "Gate", "Strafe jump" };
		static const char* const detail[5] = { "yaw -44 \xB7 W \xB7 autosprint", "", "9.600 m \xB7 wait 4 \xB7 a note that is far too long for its column and is cut off where the column of ticks begins", "yaw -35 \xB7 W D", "right \xB7 11.800 m" };
		static const char* const tick[5] = { "0", "118", "131", "402", "418" };
		for (int i = 0; i < 5; ++i)
		{
			SRect row = { window.x0 + c.P(4), first + i * row_h, window.x1 - c.P(4), first + (i + 1) * row_h };
			OutlineRow(c, row, dot[i], index[i], title[i], detail[i], tick[i], i == 3);
		}
		d.PopClip();
		d.RoundRectLine(window, c.P(kRadiusField), 1, kFieldLine);
	}
	y += c.P(160);

	Caption(c, left, y, "THEME   CATEGORIES, STATES, SPEED");
	y += c.P(28);
	{
		static const Color category[6] = { kCatTrigger, kCatKeys, kCatLook, kCatPulse, kCatMacro, kCatConsole };
		static const char* const category_name[6] = { "Triggers", "Keys", "Look", "Pulses", "Macros", "Console" };
		float x = left;
		for (int i = 0; i < 6; ++i)
		{
			SRect tab = { x, y, x + d.TextWidth(eFontSmall, category_name[i]) + c.P(28), y + c.P(24) };
			if (i == 0) Pill(c, tab, category[i], kOnAccent, category_name[i]);
			else d.TextIn(eFontSmall, tab, 0, 0, Mix(category[i], kWhite, 0.5f), category_name[i]);
			x = tab.x1 + c.P(4);
		}
		y += c.P(36);
		x = left;
		for (int i = 0; i < 6; ++i)
		{
			float line = d.LineHeight(eFontSmall);
			d.Circle(x + c.P(6), y + floorf(line * 0.5f) + 1, c.P(5), category[i]);
			x = d.Text(eFontSmall, x + c.P(18), y, kTextDim, category_name[i]) + c.P(16);
		}
		y += c.P(32);
		static const Color state[4] = { kVerified, kWarning, kError, kAccent };
		static const char* const state_name[4] = { "VERIFIED", "PREDICTED to tick 648", "DIFFERS at tick 402", "SIMULATING" };
		static const EIcon state_icon[4] = { eIconCheck, eIconWarning, eIconError, eIconLoadingStage };
		x = left;
		for (int i = 0; i < 4; ++i)
		{
			SRect chip = { x, y, x + d.TextWidth(eFontSmall, state_name[i]) + c.P(46), y + c.P(28) };
			const Color ink = Mix(state[i], kWhite, 0.35f);
			d.RoundRect(chip, Height(chip) * 0.5f, WithAlpha(state[i], 0.14f));
			d.Icon(state_icon[i], chip.x0 + c.P(20), (chip.y0 + chip.y1) * 0.5f, c.P(16), ink);
			SRect chip_text = { chip.x0 + c.P(34), chip.y0, chip.x1, chip.y1 };
			d.TextIn(eFontSmall, chip_text, -1, 0, ink, state_name[i]);
			x = chip.x1 + c.P(8);
			if (i == 1) { x = left; y += c.P(36); }
		}
		y += c.P(44);
		// The trail's colours from 0 to 14 m/s and beyond.
		const float ramp_w = right - left;
		for (int i = 0; i < (int)ramp_w; ++i)
			d.Rect(MakeRect(left + i, y, 1, c.P(12)), SpeedColor(16.f * i / ramp_w));
		y += c.P(16);
		static const char* const mark[3] = { "0 m/s", "7", "14" };
		for (int i = 0; i < 3; ++i) d.Text(eFontSmall, left + floorf(ramp_w * (7.f * i / 16)), y, kTextDim, mark[i]);
	}
}

// What the editor puts over the game world, without a panel under it.
static void DrawWorld(SCanvas& c, const SRect& area)
{
	CDrawList& d = c.list;
	const float x0 = area.x0, y0 = area.y0;
	CaptionOnWorld(c, x0, y0, "OVER THE WORLD");
	// The path in three speeds, a gate across it and its nodes.
	static const float path[] = { 20, 236, 110, 204, 200, 180, 262, 140, 310, 116, 350, 140, 420, 110, 480, 62, 536, 88, 588, 70 };
	std::vector<float> xy(20);
	for (int i = 0; i < 10; ++i) { xy[i * 2] = x0 + c.P(path[i * 2]); xy[i * 2 + 1] = y0 + c.P(path[i * 2 + 1]); }
	d.Polyline(&xy[0], 3, c.W(6), SpeedColor(1), false);
	d.Polyline(&xy[4], 4, c.W(5), SpeedColor(6), false);
	d.Polyline(&xy[10], 5, c.W(4), SpeedColor(13), false);
	const float gate[8] = { x0 + c.P(326), y0 + c.P(170), x0 + c.P(372), y0 + c.P(148), x0 + c.P(372), y0 + c.P(76), x0 + c.P(326), y0 + c.P(98) };
	d.ConvexFill(gate, 4, WithAlpha(kAccent, 0.26f));
	d.Polyline(gate, 4, c.W(3), kAccentHot, true);
	for (int i = 0; i < 4; ++i)
	{
		SRect handle = { gate[i * 2] - c.P(5), gate[i * 2 + 1] - c.P(5), gate[i * 2] + c.P(5), gate[i * 2 + 1] + c.P(5) };
		d.Rect(Inset(handle, -1), kOnAccent); d.Rect(handle, kText);
	}
	NodeDisc(c, xy[0], xy[1], kStart, "0", false);
	NodeDisc(c, xy[4], xy[5], kCatMacro, "1", false);
	NodeDisc(c, xy[10], xy[11], kAccentHot, "2", true);
	NodeDisc(c, xy[18], xy[19], kCatMacro, "3", false);
	// A jump label, a toast and the tooltip of the ghost.
	SRect jump = { x0 + c.P(400), y0 + c.P(14), x0 + c.P(400 + 166), y0 + c.P(14 + 26) };
	Pill(c, jump, kPanelFill, kText, "jump 9.600 m \xB7 11.300 m/s");
	SRect toast = { x0 + c.P(20), y0 + c.P(48), x0 + c.P(20 + 290), y0 + c.P(48 + 32) };
	d.Shadow(toast, Height(toast) * 0.5f, c.P(kShadowSize), kShadow);
	d.RoundRect(toast, Height(toast) * 0.5f, kPanelFill); d.RoundRectLine(toast, Height(toast) * 0.5f, 1, kWidget);
	d.Circle(toast.x0 + c.P(20), (toast.y0 + toast.y1) * 0.5f, c.P(4), kAccent);
	SRect toast_text = { toast.x0 + c.P(34), toast.y0, toast.x1, toast.y1 };
	d.TextIn(eFontSmall, toast_text, -1, 0, kText, "Path updated from tick 402 in 0.21 s");
	SRect tip = { x0 + c.P(20), y0 + c.P(276), x0 + c.P(20 + 236), y0 + c.P(276 + 52) };
	d.Shadow(tip, c.P(kRadiusPanel), c.P(kShadowSize), kShadow);
	d.RoundRect(tip, c.P(kRadiusPanel), kPanelFill); d.RoundRectLine(tip, c.P(kRadiusPanel), 1, kWidget);
	d.Text(eFontSmall, tip.x0 + c.P(12), tip.y0 + c.P(8), kText, "tick 648 \xB7 6.480 s");
	d.Text(eFontSmall, tip.x0 + c.P(12), tip.y0 + c.P(27), kTextDim, "12.400 m/s \xB7 1.900 m above ground");
	// The transport of the top bar on a strip of glass: buttons of 44 with the play button a disc.
	SRect bar = { x0 + c.P(272), y0 + c.P(284), x0 + c.P(272 + 336), y0 + c.P(284 + 44) };
	Glass(c, bar);
	const float mid = (bar.y0 + bar.y1) * 0.5f;
	static const EIcon transport[5] = { eIconToStart, eIconStepBack, eIconPlay, eIconStepForward, eIconToEnd };
	for (int i = 0; i < 5; ++i)
	{
		float cx = bar.x0 + c.P(30) + i * c.P(46);
		if (i == 2) d.Circle(cx, mid, c.P(22), kAccent);
		d.Icon(transport[i], cx, mid, c.P(20), i == 2 ? kOnAccent : kText);
	}
	d.Icon(eIconUndo, bar.x1 - c.P(70), mid, c.P(20), kText);
	d.Icon(eIconRedo, bar.x1 - c.P(26), mid, c.P(20), kTextDim);
}

TAS_PREVIEW_PAGE(primitives)
{
	// The page is laid out for 1920 by 1080 and scaled by the height; a wider or narrower picture
	// shows more or less of the backdrop at the right.
	const float w = (float)c.width, h = (float)c.height, horizon = c.P(kBackdropHorizon);
	c.list.Rect(MakeRect(0, 0, w, horizon), kBackdropSky);
	c.list.Rect(MakeRect(0, horizon, w, h - horizon), kBackdropGround);
	DrawFonts(c, c.Box(24, 24, 620, 468));
	DrawIcons(c, c.Box(24, 504, 620, 552));
	DrawShapes(c, c.Box(656, 24, 620, 860));
	DrawShadows(c, c.Box(672, 904, 588, 152));
	DrawTextAndTheme(c, c.Box(1288, 24, 608, 676));
	DrawWorld(c, c.Box(1288, 716, 608, 340));
}
