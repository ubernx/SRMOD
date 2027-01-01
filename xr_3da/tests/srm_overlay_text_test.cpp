// Standalone test of srm_demo/overlay/SrmPanelText.h (design 6.5,
// D7 to D9): the lists are made by the drawing of SrmOverlayLayout.h, which is the one of the game, and read back.
//
//   cmd /c "xr_3da\tests\build_srm_test.bat srm_overlay_text_test ../srm_demo/overlay/SrmPanelText.cpp"
//   set SRM_TEST_OUT=srm_overlay_text_test_x87 and the same with /arch:SSE /DSRM_TEST_X87_24 (XR_3DA has no /fp:fast)
#define _CRT_SECURE_NO_WARNINGS
#include <memory>

#include "srm_overlay_fake.h"
#include "srm_demo/overlay/SrmPanelText.h"

static SFakePanel Panel()
{
	SFakePanel p;
	p.rows = {
		{ "Cordon", "0:13.000", true, 13.0, SPS_DONE, true, 12.5 },
		{ "Garbage", "0:30.000", true, 30.0, SPS_SKIPPED, true, 20.0 },
		{ "Total", "0:50.000", true, 50.0, SPS_DONE, true, 75.25 },		// a split may bear that name
		{ "Map", "1:01.000", true, 61.0, SPS_PENDING, false, 0 },
		{ "Bar", "no time", false, 0, SPS_PENDING, false, 0 },
	};
	p.done = 3;
	p.rta = 75.5;
	p.igt = 70.25;
	p.map = 1.125;
	p.show_total = true;
	p.total = 70.25;
	return p;
}

static void check_panel(const SPanelText& t, const char* what)
{
	const std::string w = what;
	check(!strcmp(t.category, "Any% (Novice, 1.0000)"), w + ": category");
	check(t.rta.has && !strcmp(t.rta.text, "1:15.500") && t.rta.us == 75500000 && t.rta.decimals == 3, w + ": RTA");
	check(t.igt.has && t.igt.us == 70250000 && t.map.has && t.map.us == 1125000, w + ": IGT and Map");
	check(t.total.has && t.total.us == 70250000, w + ": Total");
	if (!check(t.row_count == 5, w + ": rows"))
		return;
	check(!strcmp(t.row[0].name, "Cordon") && !strcmp(t.row[0].time, "0:12.500") && !strcmp(t.row[0].delta, "(-0.5)") &&
		t.row[0].delta_colour == 0xFF00FF00u, w + ": a done row");
	check(!strcmp(t.row[1].time, " - ") && !t.row[1].delta[0], w + ": a skipped row");
	check(!strcmp(t.row[2].name, "Total") && !strcmp(t.row[2].delta, "(+5.25)") && t.row[2].delta_colour == 0xFFFF0000u,
		w + ": the delta of a late split");
	check(!strcmp(t.row[3].name, "Map") && !strcmp(t.row[3].time, "1:01.000") && !t.row[3].delta[0], w + ": a pending row");
	check(!strcmp(t.row[4].time, "no time"), w + ": a reference that is no time");
}

static void test_panel(SLiveList& list)
{
	SPanelText t;
	list.Clear(1920, 1000);
	check(!ReadPanel(list.List(), t), "an empty list");
	DrawPanel(list, Panel(), TimerLook());
	check(ReadPanel(list.List(), t), "a panel");
	check_panel(t, "plain");

	// Without the finish, the label Total has no value behind it; without IGT its field stays empty.
	SFakePanel p = Panel();
	p.show_total = false;
	STimerLook look = TimerLook();
	look.run_time = false;
	list.Clear(1920, 1000);
	DrawPanel(list, p, look);
	check(ReadPanel(list.List(), t) && !t.total.has && !t.igt.has && t.rta.has && t.map.has && t.row_count == 5, "parts off");
}

// A loading list: group 11 holds speedometer, position and panel of each of two passes, and texts of others come between.
static void test_loading(SLiveList& list)
{
	double first[SL_COUNT] = {}, second[SL_COUNT] = {};
	first[SL_HORIZONTAL] = 1.0;
	second[SL_HORIZONTAL] = 2.0;
	SPositionValues v = {};
	v.level = "l01_escape";
	SFakePanel a = Panel(), b = Panel();
	a.rta = 1.0;

	for (int labels = 0; labels < 2; ++labels) {
		SSpeedLook look = SpeedLook();
		look.labels = labels != 0;
		list.Clear(1920, 1000);
		{
			CListFont other(list);
			other.Begin(3, 11, g_table.t, 1, 20.f);
			other.Out(900, 900, "Loading...");
			other.Flush();
		}
		for (int pass = 0; pass < 2; ++pass) {
			DrawSpeed(list, look, pass ? second : first, 11);
			DrawPos(list, v, 50, 180, 11);
			DrawPanel(list, pass ? b : a, TimerLook());
		}
		SPanelText t;
		check(ReadPanel(list.List(), t), "loading: a panel");
		check_panel(t, "the last copy");
		SSpeedText s;
		check(ReadSpeed(list.List(), s), "loading: speed");
		if (labels) {
			check(s.has[SL_HORIZONTAL] && !strcmp(s.text[SL_HORIZONTAL], "ups:\t 2.000") && s.has[SL_DISTANCE] &&
				!s.has[SL_MAX] && !s.unlabelled_count, "loading: labelled lines of the last copy");
		} else {
			check(!s.has[SL_HORIZONTAL] && s.unlabelled_count == 4 && !strcmp(s.unlabelled[0], "2.000") &&
				!strcmp(s.unlabelled[1], "0.000"), "loading: unlabelled lines of the last copy");
		}
		SPositionText pos;
		check(ReadPosition(list.List(), pos) && pos.has[0] && !strcmp(pos.text[0], "pos: n/a") && pos.has[3] &&
			!strcmp(pos.text[3], "level: l01_escape"), "loading: position");
	}
}

static void test_own_groups(SLiveList& list)
{
	double value[SL_COUNT] = {};
	value[SL_VERTICAL] = -3.25;
	SPositionValues v = {};
	v.actor = true;
	v.yaw = 90.f;
	list.Clear(1920, 1000);
	DrawSpeed(list, SpeedLook(), value);
	DrawPos(list, v, 50, 180);
	SSpeedText s;
	SPositionText pos;
	SPanelText t;
	check(ReadSpeed(list.List(), s) && !strcmp(s.text[SL_VERTICAL], "vups:\t -3.250"), "group 12");
	check(ReadPosition(list.List(), pos) && !strcmp(pos.text[1], "yaw: 90.000") && !strcmp(pos.text[2], "pitch: 0.000"),
		"group 13");
	check(!ReadPanel(list.List(), t), "no panel");

	// Without labels the lines are told by their place, also beside a panel.
	SSpeedLook look = SpeedLook();
	look.labels = false;
	list.Clear(1920, 1000);
	DrawSpeed(list, look, value);
	DrawPanel(list, Panel(), TimerLook());
	check(ReadSpeed(list.List(), s) && s.unlabelled_count == 4 && !strcmp(s.unlabelled[1], "-3.250"), "unlabelled");

	// A broken command (vertices outside the list) is left out.
	S2DList l = list.List();
	l.vertex_total = 0;
	check(!ReadSpeed(l, s) && !ReadPanel(l, t) && !ReadPosition(l, pos), "no vertices");
}

static void test_hold()
{
	check(HoldInside(1000000, "0:02.50") == 2500000, "below the text");
	check(HoldInside(2505000, "0:02.50") == 2505000, "inside");
	check(HoldInside(2510000, "0:02.50") == 2509999, "above");
	check(HoldInside(9000000, "0:02") == 2999999, "no decimals");
	check(HoldInside(123, "?") == 123 && HoldInside(123, "") == 123, "no text");
}

static void test_merge(SLiveList& list)
{
	const uint64_t f = 10000000;
	SOverlaySplit splits[kOverlayMaxSplits] = {};
	splits[0] = { SPS_DONE, true, 125000000 };		// 12.5 s
	splits[1] = { SPS_SKIPPED, true, 200000000 };
	splits[2] = { SPS_DONE, true, 752500000 };		// 75.25 s
	static STimerTable table;
	uint8_t seen[kOverlayMaxSplits] = {};
	memset(&table, 0, sizeof(table));

	// Only done rows first: the references come from time and delta, to the middle of what the truncation leaves.
	SPanelText t;
	list.Clear(1920, 1000);
	DrawPanel(list, Panel(), TimerLook());
	ReadPanel(list.List(), t);
	t.row_count = 3;
	MergePanel(t, 3, false, splits, f, table, seen);
	SSrmPrecise precise;
	check(table.count == 3 && !strcmp(table.category, "Any% (Novice, 1.0000)") && seen[0] == 1 && seen[2] == 1, "done rows");
	// The time of row 0 has 3 decimals: 12.5 s and (-0.5) give 13 s within half a unit.
	check(table.split[0].has_ref && fabs(table.split[0].ref_s - 13.0005) < 1e-9, "a negative delta");
	check(table.split[2].has_ref && fabs(table.split[2].ref_s - 49.9995) < 1e-9, "a positive delta");
	check(!table.split[1].has_ref && !strcmp(table.split[1].id, "Garbage"), "a skipped row gives its name");

	// The pending rows win, and stay when the split is done later.
	list.Clear(1920, 1000);
	SFakePanel p = Panel();
	p.done = 0;
	DrawPanel(list, p, TimerLook());
	ReadPanel(list.List(), t);
	MergePanel(t, 0, false, splits, f, table, seen);
	check(table.count == 5 && seen[0] == 2 && table.split[0].has_ref && table.split[0].ref_s == 13.0, "pending");
	check(!table.split[4].has_ref && !strcmp(table.split[4].text, "no time"), "a reference that is no time");
	list.Clear(1920, 1000);
	DrawPanel(list, Panel(), TimerLook());
	ReadPanel(list.List(), t);
	MergePanel(t, 3, false, splits, f, table, seen);
	check(table.split[0].ref_s == 13.0 && seen[0] == 2, "a done row does not replace a pending reference");

	// Absolute: the delta is against the sum of the references up to the row.
	memset(&table, 0, sizeof(table));
	memset(seen, 0, sizeof(seen));
	STimerLook look = TimerLook();
	look.splits_absolute = true;
	list.Clear(1920, 1000);
	DrawPanel(list, Panel(), look);
	ReadPanel(list.List(), t);
	t.row_count = 3;
	MergePanel(t, 3, true, splits, f, table, seen);
	check(fabs(table.split[0].ref_s - 13.0005) < 1e-9, "absolute, first row");
	check(!table.split[2].has_ref, "absolute: the reference of the skipped row before is unknown");
	SPanelText made = t;
	strcpy_s(made.row[1].time, "0:20.000");
	strcpy_s(made.row[1].delta, "(-23)");
	splits[1].state = SPS_DONE;
	memset(&table, 0, sizeof(table));
	memset(seen, 0, sizeof(seen));
	MergePanel(made, 3, true, splits, f, table, seen);
	// The sums are 13.0005, then 20 + 23 + 0.0005, then 75.25 + 17.75 + 0.0005: each reference is a difference.
	check(table.split[1].has_ref && fabs(table.split[1].ref_s - 30.0) < 1e-6, "absolute, second row");
	check(table.split[2].has_ref && fabs(table.split[2].ref_s - 50.0) < 1e-6, "absolute, third row");

	// The window: with 12 splits done, row 0 of the panel is split 3.
	memset(&table, 0, sizeof(table));
	memset(seen, 0, sizeof(seen));
	MergePanel(t, 12, false, splits, f, table, seen);
	check(seen[3] == 1 && !seen[0] && !strcmp(table.split[3].id, "Cordon") && table.count == 6, "window");

	// Rows never seen: from the configuration when it agrees, else "?".
	static STimerTable game;
	memset(&game, 0, sizeof(game));
	game.count = 6;
	strcpy_s(game.category, "game");
	static const char* const names[6] = { "n0", "n1", "n2", "Cordon", "Garbage", "Total" };
	for (int i = 0; i < 6; ++i)
		strcpy_s(game.split[i].id, names[i]);
	static STimerTable a;
	a = table;
	FillUnseen(a, 6, game, seen);
	check(a.count == 6 && !strcmp(a.split[0].id, "n0") && !strcmp(a.split[3].id, "Cordon"), "the game's table agrees");
	strcpy_s(game.split[3].id, "other");
	a = table;
	FillUnseen(a, 6, game, seen);
	check(!strcmp(a.split[0].id, "?") && !a.split[0].has_ref, "the game's table differs");
	a = table;
	FillUnseen(a, 1000, game, seen);
	check(a.count == kOverlayMaxSplits, "the count is held");
}

// A take comes from anyone: a recorded speed line is taken only as a number that the game can have written, and the
// line that is formatted again from any value fits its buffer (more would end the process).
static void test_hostile_speed()
{
	check(IsNumberLine("0.000") && IsNumberLine("-12.500") && IsNumberLine("123456789012.000"), "numbers");
	check(!IsNumberLine("1234567890123.000") && !IsNumberLine("1e300") && !IsNumberLine("1.00") &&
		!IsNumberLine("1.0000") && !IsNumberLine(" 1.000") && !IsNumberLine("1.000 ") && !IsNumberLine(""), "no numbers");
	const char* n = SpeedLineNumber("ups:\t 7.250", SL_HORIZONTAL);
	check(n && !strcmp(n, "7.250"), "a labelled line");
	check(!SpeedLineNumber("ups:\t 1e300", SL_HORIZONTAL) && !SpeedLineNumber("ups:\t 1234567890123.000", SL_HORIZONTAL) &&
		!SpeedLineNumber("ups:", SL_HORIZONTAL) && !SpeedLineNumber("ups:\t7.250", SL_HORIZONTAL) &&
		!SpeedLineNumber("max:\t 7.250", SL_HORIZONTAL), "a line that is not ours");

	char buffer[128];
	FormatSpeedLine(buffer, true, SL_HORIZONTAL, 1e300);
	check(strlen(buffer) == sizeof(buffer) - 1 && !strncmp(buffer, "ups:\t 1", 7), "a huge value is cut");
	FormatSpeedLine(buffer, false, SL_HORIZONTAL, -1e300);
	check(strlen(buffer) == sizeof(buffer) - 1, "without a label too");
}

static void test_crosshair_and_statistics()
{
	S2DCmd cmd[6] = {};
	cmd[0].group = 2;
	S2DList l = { 1920, 1080, 0, 1, cmd, NULL, 0 };
	check(!CrossMayBeMade(l), "the HUD is hidden");
	cmd[1].group = 1;
	l.count = 2;
	check(CrossMayBeMade(l), "the HUD is drawn");
	S2DVertex vtx[4];
	memset(vtx, 0, sizeof(vtx));
	l.vtx = vtx;
	l.vertex_total = 4;
	l.count = 3;
	cmd[2].group = 9;			// a tutorial hint: its text, the game keeps the crosshair
	cmd[2].prim = PRIM_TEXT;
	cmd[2].vertex_count = 1;
	vtx[0].x = 960;
	vtx[0].y = 560;
	check(CrossMayBeMade(l), "a hint text");
	cmd[2].prim = PRIM_QUAD;	// and a small picture beside it
	cmd[2].vertex_count = 2;
	vtx[1].x = 992;
	vtx[1].y = 592;
	check(CrossMayBeMade(l), "a small picture of a hint");
	vtx[0].x = vtx[0].y = 0;	// a film or a picture of a sequence
	vtx[1].x = 1920;
	vtx[1].y = 1080;
	check(!CrossMayBeMade(l), "a sequence over the picture");
	vtx[0].y = 140;				// with black bars above and below
	vtx[1].y = 940;
	check(!CrossMayBeMade(l), "a film with bars");
	vtx[0].x = vtx[0].y = 0;	// two halves of one picture
	vtx[1].x = 960;
	vtx[1].y = 1080;
	cmd[3] = cmd[2];
	cmd[3].first_vertex = 2;
	vtx[2].x = 960;
	vtx[3].x = 1920;
	vtx[3].y = 1080;
	cmd[2].vertex_count = cmd[3].vertex_count = 2;
	l.count = 4;
	check(!CrossMayBeMade(l), "a picture in two parts");
	cmd[2].first_vertex = 3;	// out of the list: not read
	l.count = 3;
	check(CrossMayBeMade(l), "a command outside its vertices");
	cmd[2].first_vertex = 0;
	cmd[2].group = 14;
	check(!CrossMayBeMade(l), "a loading picture");
	memset(cmd + 2, 0, 2 * sizeof(cmd[0]));

	check(CrosshairClass("WP_AK74") && CrosshairClass("W_AK74") && CrosshairClass("WP_KNIFE"), "weapons");
	check(!CrosshairClass("WP_BINOC") && !CrosshairClass("W_BINOC") && !CrosshairClass("II_BOLT") &&
		!CrosshairClass("G_F1_S") && !CrosshairClass("") && !CrosshairClass(NULL), "no weapons");

	// The statistics are the group 16 texts of the font that the FPS line has.
	memset(cmd, 0, sizeof(cmd));
	const uint8_t text = 3;
	const struct { uint8_t group; uint32_t font; const char* text; } made[5] = {
		{ 16, 7, "other overlay" }, { 16, 5, "FPS/RFPS:    60.0/60.0" }, { 16, 5, "TPS:    1.00 M" }, { 1, 5, "HUD" },
		{ 16, 5, "errors" } };
	for (int i = 0; i < 5; ++i) {
		cmd[i].prim = text;
		cmd[i].group = made[i].group;
		cmd[i].font = made[i].font;
		strcpy_s(cmd[i].text, made[i].text);
	}
	l.count = 5;
	S2DCmd kept[6];
	check(CopyWithoutStatistics(l, NULL) == 2, "counted");
	check(CopyWithoutStatistics(l, kept) == 2 && !strcmp(kept[0].text, "other overlay") && !strcmp(kept[1].text, "HUD"), "left out");
	strcpy_s(cmd[1].text, "no statistics");
	check(CopyWithoutStatistics(l, NULL) == 5, "a list without them stays whole");
}

// The first line under the crosshair: where the game's font puts it, floored in single precision.
static void test_cross_text_place()
{
	// 720, 1080 and 1440 are the rows of recorded takes (distance at 377; names, where the distance goes, at 567 and 755).
	const struct { uint32_t width, height; float x, y; } want[] = { { 1280, 720, 640, 377 }, { 1366, 768, 683, 403 },
		{ 1600, 900, 800, 472 }, { 1920, 1080, 960, 567 }, { 2560, 1440, 1280, 755 }, { 1281, 720, 640, 377 } };
	for (const auto& w : want) {
		float x = 0, y = 0;
		CrossTextPlace(w.width, w.height, x, y);
		check(x == w.x && y == w.y, "crosshair text place");
	}
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	std::unique_ptr<SLiveList> list(new SLiveList);
	test_panel(*list);
	test_loading(*list);
	test_own_groups(*list);
	test_hold();
	test_merge(*list);
	test_hostile_speed();
	test_crosshair_and_statistics();
	test_cross_text_place();
	printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "passed", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
