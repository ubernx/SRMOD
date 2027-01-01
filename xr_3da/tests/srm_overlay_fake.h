#pragma once

// What the two tests of srm_demo/overlay share: a made glyph table (every glyph 10 texels wide, lines 20 high) and the
// values of a timer panel.

#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "srm_demo/overlay/SrmListFont.h"
#include "srm_demo/overlay/SrmOverlayLayout.h"

using namespace srmd;

static int g_failed = 0, g_checks = 0;

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 40)
		printf("FAIL: %s\n", what.c_str());
	return ok;
}

struct STable
{
	float t[kFontTableFloats];
	STable()
	{
		memset(t, 0, sizeof(t));
		t[kFontTexWidth] = t[kFontTexHeight] = 256.f;
		t[kFontLineHeight] = 20.f;
		t[kFontIntervalX] = 1.f;
		t[kFontCount] = 256.f;
		for (int i = 0; i < 256; ++i)
			t[kFontTableHead + 3 * i + 2] = 10.f;
	}
};
static const STable g_table;

struct SRow { const char* name; const char* ref_text; bool has_ref; double ref; uint32_t state; bool known; double time; };

struct SFakePanel
{
	const char* category = "Any% (Novice, 1.0000)";
	std::vector<SRow> rows;
	uint32_t done = 0;
	double rta = 0, igt = 0, map = 0, total = 0;
	bool counting = false, show_total = false;
	const char* time_text = NULL;		// of row 0
	const char* delta_text = NULL;		// of row 0

	const char* Category() const { return category; }
	uint32_t Count() const { return uint32_t(rows.size()); }
	const char* Name(uint32_t i) const { return rows[i].name; }
	const char* RefText(uint32_t i) const { return rows[i].ref_text; }
	bool HasRef(uint32_t i) const { return rows[i].has_ref; }
	double Ref(uint32_t i) const { return rows[i].ref; }
	uint32_t Done() const { return done; }
	uint32_t State(uint32_t i) const { return rows[i].state; }
	bool Known(uint32_t i) const { return rows[i].known; }
	double Time(uint32_t i) const { return rows[i].time; }
	const char* TimeText(uint32_t i) const { return i ? NULL : time_text; }
	const char* DeltaText(uint32_t i, uint32_t& colour) const
	{
		if (i || !delta_text)
			return NULL;
		colour = 0xFF123456u;
		return delta_text;
	}
	double Rta() const { return rta; }
	double Igt() const { return igt; }
	double Map() const { return map; }
	bool Counting() const { return counting; }
	bool ShowTotal() const { return show_total; }
	double Total() const { return total; }
};

static STimerLook TimerLook()
{
	STimerLook l = {};
	l.on = l.real_time = l.run_time = l.map_time = l.splits = true;
	l.precision = 3;
	l.size = 1.f;
	l.heading = 0xFF000001u;
	l.run_idle = 0xFF000002u;
	l.run_active = 0xFF000003u;
	l.map_idle = 0xFF000004u;
	l.map_active = 0xFF000005u;
	l.real_idle = 0xFF000006u;
	l.real_active = 0xFF000007u;
	l.splits_maps = 0xFF000008u;
	l.splits_times = 0xFF000009u;
	l.total_label = 0xFF00000Au;
	l.total_time = 0xFF00000Bu;
	return l;
}

static SSpeedLook SpeedLook()
{
	SSpeedLook l = {};
	l.on = l.labels = true;
	l.x = l.y = 50;
	l.size = 2.f;
	l.line[SL_HORIZONTAL] = l.line[SL_VERTICAL] = l.line[SL_AVERAGE] = l.line[SL_DISTANCE] = true;
	return l;
}

// One overlay into the list, in 'group'.
static void DrawPanel(SLiveList& list, const SFakePanel& panel, const STimerLook& look, uint8_t group = 11)
{
	CListFont font(list);
	font.Begin(0, group, g_table.t, 7, 20.f);
	float left, right, y;
	DrawTimerPanel(font, panel, look, left, right, y);
}

static void DrawSpeed(SLiveList& list, const SSpeedLook& look, const double (&value)[SL_COUNT], uint8_t group = 12,
	const char* const* text = NULL)
{
	CListFont font(list);
	font.Begin(1, group, g_table.t, 7, 20.f);
	const char* none[SL_COUNT] = {};
	DrawSpeedometer(font, value, text ? text : none, look);
}

static void DrawPos(SLiveList& list, const SPositionValues& v, int x, int y, uint8_t group = 13)
{
	CListFont font(list);
	font.Begin(2, group, g_table.t, 7, 20.f);
	const char* none[4] = {};
	const SPositionLook look = { true, x, y, 2.f };
	DrawPosition(font, v, none, look);
}

static inline const S2DCmd* Find(const SLiveList& list, const char* text, int nth = 0)
{
	for (uint32_t i = 0; i < list.count; ++i)
		if (!strcmp(list.cmd[i].text, text) && !nth--)
			return &list.cmd[i];
	return NULL;
}
