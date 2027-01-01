// Standalone test of the demo editor's time line and transport bar (xrGame/srm_demo/ed/SrmEdTimeline.cpp, spec H.3, H.10):
// the axis with folded gaps, pixels to time and back, lanes, clicks, drags, zoom, pan, transport. From Git Bash at the root:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_ed_timeline_test"
//   intermediate/srm_tests_bin/srm_ed_timeline_test/srm_ed_timeline_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".
#define _CRT_SECURE_NO_WARNINGS
#include <float.h>
#include <chrono>
#include "xrGame/srm_ui/SrmUiDraw.inl"
#include "xrGame/srm_ui/SrmUiContext.inl"
#include "xrGame/srm_ui/SrmUiWidgets.inl"
#include "xrGame/srm_ui/SrmUiTimelineMath.inl"
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "xrGame/srm_ui/SrmCamPath.inl"
#include "xrGame/srm_demo/ed/SrmEdTimeline.cpp"
#include "srm_ui_test_util.h"
#include "srm_ed_fake_model.h"

using namespace srmd::ed;
using namespace srmui::ui;
using namespace srm_test;

static const int64_t kMs = 1000, kSecond = 1000000, kHour = 3600 * kSecond;
static SAtlas g_atlas;

static srmui::SCamKey KeyAt(int64_t t_us) { srmui::SCamKey k = srmui::CamDefaultKey(); k.t_us = t_us; return k; }

static void AddShot(SEdProject& p, const char* name, int kind, int64_t t_in, int64_t t_out)
{
	srmui::SCamShot shot = {};
	shot.path = srmui::CamDefaultPath();
	snprintf(shot.name, sizeof(shot.name), "%s", name);
	shot.kind = kind; shot.t_in = shot.t_first = t_in; shot.t_out = t_out;
	p.shots.push_back(shot);
}

static void AddRange(SEdProject& p, const char* name, int64_t t_in, int64_t t_out)
{
	SEdRange range = {};
	snprintf(range.name, sizeof(range.name), "%s", name);
	range.t_in = t_in; range.t_out = t_out;
	p.ranges.push_back(range);
}

// What the shell does around the panel, as far as the panel needs it: the commands it emits, the end of a drag.
struct SBench
{
	CFakeModel m;
	SEdState s;
	SEdProject p;
	CContext ui;
	SDrawLog log;
	SRect r;
	std::vector<SEdLane> lanes;
	std::vector<SEdCmd> cmds, all;          // of the last frame, of all frames
	double time;
	int undo_steps;

	SBench() : s(), p(), time(0), undo_steps(0)
	{
		r = MakeRect(0, 880, 1920, 190);
		s.play.t_us = 100 * kSecond; s.play.speed = 1; s.play.direction = 1;
		AddShot(p, "intro", srmui::eShotPath, 500 * kSecond, 700 * kSecond);
		p.shots[0].path.key.push_back(KeyAt(0)); p.shots[0].path.key.push_back(KeyAt(80 * kSecond)); p.shots[0].path.key.push_back(KeyAt(200 * kSecond));
		AddShot(p, "behind", srmui::eShotThird, 900 * kSecond, 1100 * kSecond);
		AddRange(p, "r1", 600 * kSecond, 1000 * kSecond);
	}
	void Run(const SEdCmd& c)
	{
		switch (c.id)
		{
		case CMD_SEEK: s.play.t_us = c.t; break;
		case CMD_SHOT_SELECT: s.sel = SEdSelection(); s.sel.kind = eSelShot; s.sel.shot = c.i; break;
		case CMD_KEY_SELECT:
			if (c.f[0] == 0 || s.sel.kind != eSelKeys) s.sel.keys.clear();
			s.sel.kind = eSelKeys; s.sel.keys.push_back(c.i);
			break;
		case CMD_SELECT: s.sel = SEdSelection(); s.sel.kind = (int)c.f[0]; s.sel.index = c.i; break;
		case CMD_KEY_NUDGE:
			CHECK(c.i == 0 && c.t != 0);
			if (s.sel.kind == eSelSpeed) { p.speed[s.sel.index].t_us += c.t; s.drag.changed = true; }
			else if (s.sel.kind == eSelKeys)
			{
				srmui::SCamShot& shot = p.shots[s.sel.shot];
				if (srmui::CamShiftKeys(shot.path, s.sel.keys.front(), s.sel.keys.back(), c.t) != 0) s.drag.changed = true;
				shot.t_first += srmui::CamRebase(shot.path);
			}
			else CHECK(!"a nudge without a selection");
			break;
		case CMD_RANGE_IN: if (c.i >= 0) p.ranges[c.i].t_in = c.t; s.drag.changed = true; break;
		case CMD_RANGE_OUT: if (c.i >= 0) p.ranges[c.i].t_out = c.t; s.drag.changed = true; break;
		default: break;
		}
	}
	void Frame(SInput in)
	{
		time += 1.0 / 60;
		in.time = time;
		cmds.clear();
		EdTimelineBuild(s, p, m, lanes);
		ui.BeginFrame(in, &g_atlas);
		log = SDrawLog();
		ui.Draw().SetLog(&log);
		EdTimelinePanel(ui, r, lanes, p, m, s, cmds);
		ui.EndFrame();
		CHECK(ListIsValid(ui.Draw()));
		for (size_t i = 0; i < cmds.size(); ++i) { Run(cmds[i]); all.push_back(cmds[i]); }
		if (s.drag.kind != eDragNone && !in.down[0]) { if (s.drag.changed) ++undo_steps; s.drag = SEdDrag(); }
	}
	static SInput Move(float x, float y, bool shift = false, bool ctrl = false) { SInput in = MakeInput(x, y, 0); in.shift = shift; in.ctrl = ctrl; Hold(in); return in; }
	void At(float x, float y) { Frame(MakeInput(x, y, 0)); }
	void Down(float x, float y, bool shift = false) { SInput in = MakeInput(x, y, 0); in.shift = shift; Frame(Press(in)); Frame(Move(x, y, shift)); }
	void Up(float x, float y, bool shift = false) { SInput in = MakeInput(x, y, 0); in.shift = shift; Frame(Release(in)); }
	void Click(float x, float y, bool shift = false) { Down(x, y, shift); Up(x, y, shift); }
	float X(int64_t t_us) const { return EdTimelineX(s, CEdTimeAxis(m), t_us); }
	int64_t T(float x) const { return EdTimelineTime(s, CEdTimeAxis(m), x); }
	void View(int64_t t0, int64_t t1) { EdTimelineShow(s, CEdTimeAxis(m), t0, t1); }
	// The middle of a lane, from the caption beside it (drawn letter by letter in capitals).
	float Y(const char* title) const
	{
		const size_t n = strlen(title);
		for (size_t i = 0; i + n <= log.texts.size(); ++i)
		{
			size_t k = 0;
			while (k < n && log.texts[i + k].color == kTextDim && log.texts[i + k].text.size() == 1 && log.texts[i + k].text[0] == title[k] - 32) ++k;
			if (k == n) return log.texts[i].y + log.texts[i].h * 0.5f;
		}
		CHECK(!"lane title");
		return 0;
	}
	int Count(EEdCmd id) const { int n = 0; for (size_t i = 0; i < all.size(); ++i) n += all[i].id == id; return n; }
	SEdCmd Last(EEdCmd id) const { for (size_t i = all.size(); i-- > 0; ) if (all[i].id == id) return all[i]; SEdCmd none = {}; none.i = -99; none.t = -99; return none; }
	bool HasTip(const char* text) const { return ui.TooltipText().find(text) != std::string::npos; }
};

// A take of one length with one level, for the arithmetic.
static void PlainTake(CFakeModel& m, int64_t length_us)
{
	m.segments.clear(); m.marks.clear();
	SEdSegment s = {};
	s.kind = eSegLevel; s.t1_us = length_us; s.installed = true;
	m.segments.push_back(s);
	m.info.length_us = m.info.sealed_us = length_us;
}

// ---------------------------------------------------------------------------------------------

static void axis_folds_gaps()
{
	CFakeModel m;
	const CEdTimeAxis axis(m);
	CHECK(axis.LineLength() == m.info.length_us - 300 * kSecond);
	CHECK(axis.ToLine(1400 * kSecond) == 1400 * kSecond && axis.ToLine(1550 * kSecond) == 1400 * kSecond && axis.ToLine(1700 * kSecond) == 1400 * kSecond);
	CHECK(axis.ToLine(1700 * kSecond + 1) == 1400 * kSecond + 1);
	CHECK(axis.ToDemo(1400 * kSecond - 1) == 1400 * kSecond - 1 && axis.ToDemo(1400 * kSecond) == 1700 * kSecond);
	CHECK(axis.GapAt(1399 * kSecond) == 0 && axis.GapAt(1700 * kSecond) == 0 && axis.GapAt(1500 * kSecond) && axis.GapAt(1500 * kSecond)[1] == 1700 * kSecond);
	for (int64_t t = 0; t <= m.info.length_us; t += 777777) if (!axis.GapAt(t)) CHECK(axis.ToDemo(axis.ToLine(t)) == t);
	// Damaged segments: overlapping, backwards and outside gaps are left out.
	SEdSegment bad = {};
	bad.kind = eSegGap; bad.t0_us = 1500 * kSecond; bad.t1_us = 1600 * kSecond; m.segments.push_back(bad);
	bad.t0_us = 2000 * kSecond; bad.t1_us = 1900 * kSecond; m.segments.push_back(bad);
	bad.t0_us = 2000 * kSecond; bad.t1_us = 99000 * kSecond; m.segments.push_back(bad);
	CHECK(CEdTimeAxis(m).LineLength() == axis.LineLength());
	// A length that no take has is held to the limit of every time in the editor.
	PlainTake(m, 1LL << 62);
	CHECK(CEdTimeAxis(m).Length() == srmui::kCamMaxTime);
}

static void pixels_and_time_over_ten_hours()
{
	CFakeModel m;
	PlainTake(m, 10 * kHour);
	const CEdTimeAxis axis(m);
	SEdState s = {};
	s.map.x0 = 100; s.map.x1 = 1900;
	const int64_t widths[] = { 20 * kMs, 100 * kMs, kSecond, 10 * kSecond, 60 * kSecond, kHour, 10 * kHour };
	float worst = 0;
	for (size_t w = 0; w < sizeof(widths) / sizeof(widths[0]); ++w)
		for (int64_t t0 = 0; t0 + widths[w] <= 10 * kHour; t0 += 1234567891)
		{
			EdTimelineShow(s, axis, t0, t0 + widths[w]);
			CHECK(s.map_origin_us == t0);
			const float us_per_px = (float)widths[w] / 1800;
			for (int i = 0; i <= 36; ++i)
			{
				const float x = 100 + 50.f * i;
				const int64_t t = EdTimelineTime(s, axis, x), exact = t0 + widths[w] * i / 36;
				CHECK(llabs(t - exact) <= 2 + widths[w] / 4000000);              // a float has 24 bits of the view, not of the take
				const float back = fabsf(EdTimelineX(s, axis, t) - x);
				if (back > worst) worst = back;
				CHECK(back <= 0.6f / us_per_px + 0.001f);
			}
		}
	printf("  worst way there and back: %.4f px\n", worst);
	// Near the far end of the take a microsecond is still another place.
	EdTimelineShow(s, axis, 10 * kHour - 20 * kMs, 10 * kHour);
	CHECK(EdTimelineX(s, axis, 10 * kHour - 5001) < EdTimelineX(s, axis, 10 * kHour - 5000));
}

static void zoom_keeps_the_anchor_and_the_limits()
{
	CFakeModel m;
	PlainTake(m, 10 * kHour);
	const CEdTimeAxis axis(m);
	SEdState s = {};
	s.map.x0 = 100; s.map.x1 = 1900;
	EdTimelineShow(s, axis, 0, 10 * kHour);
	const float x = 1237;
	const int64_t t = EdTimelineTime(s, axis, x);
	for (int i = 0; i < 100; ++i) EdTimelineZoom(s, axis, x, 1.25f);
	CHECK(close_to(s.map.ticks_visible, 20));
	// Every step is exact to the pixels of its view, so the anchor stays within a pixel of the widest one.
	CHECK(llabs(EdTimelineTime(s, axis, x) - t) < 10 * kHour / 1800);
	const int64_t near_t = EdTimelineTime(s, axis, x);
	EdTimelineZoom(s, axis, x, 1 / 1.25f);
	CHECK(llabs(EdTimelineTime(s, axis, x) - near_t) <= 2);
	for (int i = 0; i < 100; ++i) EdTimelineZoom(s, axis, x, 1 / 1.25f);
	CHECK(s.map_origin_us == 0 && close_to(s.map.ticks_visible / (10 * 3600 * 1000 * 1.05f), 1, 1e-4f));
	EdTimelineZoom(s, axis, x, 0); EdTimelineZoom(s, axis, x, -1);
	CHECK(s.map.ticks_visible > 0);
	// An empty take does not break the view.
	PlainTake(m, 0);
	const CEdTimeAxis empty(m);
	EdTimelineZoom(s, empty, x, 2);
	CHECK(s.map_origin_us == 0 && s.map.ticks_visible == 20 && EdTimelineTime(s, empty, x) == 0);
}

static const SEdLaneItem* Find(const SEdLane& lane, int kind, int nth = 0)
{
	for (size_t i = 0; i < lane.items.size(); ++i) if (lane.items[i].kind == kind && nth-- == 0) return &lane.items[i];
	return 0;
}

static void lanes_from_model_and_project()
{
	SBench b;
	srmui::SSpeedKey speed = { 1000 * kSecond, 0.25f };
	b.p.speed.push_back(speed);
	b.s.sel.kind = eSelKeys; b.s.sel.shot = 0; b.s.sel.keys.push_back(1);
	std::vector<SEdLane> lanes;
	EdTimelineBuild(b.s, b.p, b.m, lanes);
	CHECK(lanes.size() == eLaneCount);
	for (int i = 0; i < (int)lanes.size(); ++i) CHECK(lanes[i].id == i && lanes[i].title[0] && lanes[i].height > 0);
	// Segments: the last one is cut where the seals end.
	const std::vector<SEdLaneItem>& segments = lanes[eLaneSegment].items;
	CHECK(segments.size() == b.m.segments.size() + 1);
	CHECK(!strcmp(segments[3].label, "l01_escape") && !segments[3].hatched && !strcmp(segments[2].label, "loading"));
	CHECK(segments[6].kind == eSegGap && !strcmp(segments[6].label, "5 min"));
	CHECK(segments[9].t1_us == b.m.info.sealed_us && !segments[9].hatched && segments[10].hatched && segments[10].t0_us == b.m.info.sealed_us && segments[10].t1_us == b.m.info.length_us && segments[10].index == 9);
	// Marks: the letters, the hard reload, the save loaded by it left out, the tail.
	const SEdLane& events = lanes[eLaneEvents];
	CHECK(events.items.size() == b.m.marks.size() - 2);
	const SEdLaneItem* reload = Find(events, eItemHardReload);
	CHECK(reload && reload->label[0] == 'H' && reload->t0_us == 457200 * kMs && b.m.marks[reload->index].kind == eMarkQuickLoad);
	CHECK(Find(events, eMarkSaveLoaded) == 0);
	CHECK(Find(events, eMarkQuickLoad) && Find(events, eMarkQuickLoad)->t0_us == 1009100 * kMs);
	CHECK(Find(events, eMarkSaveWritten) && Find(events, eMarkSaveWritten)->hatched && Find(events, eMarkSaveWritten, 1) == 0);
	const struct { int kind; char letter; } letters[] = { { eMarkRunStart, 'R' }, { eMarkSplit, 's' }, { eMarkFinish, 'F' }, { eMarkTimerReset, 'X' }, { eMarkLevelChange, 'L' },
		{ eMarkQuickLoad, 'Q' }, { eMarkSaveWritten, 'S' }, { eMarkDeath, 'D' }, { eMarkPause, 'P' }, { eMarkDropped, '!' }, { eMarkTeleport, '!' } };
	for (size_t i = 0; i < sizeof(letters) / sizeof(letters[0]); ++i) { const SEdLaneItem* item = Find(events, letters[i].kind); CHECK(item && item->label[0] == letters[i].letter && !item->label[1]); }
	// Shots and their keys.
	const std::vector<SEdLaneItem>& camera = lanes[eLaneCamera].items;
	CHECK(camera.size() == 5 && camera[0].kind == srmui::eShotPath && camera[0].selected && !strcmp(camera[0].label, "intro"));
	CHECK(camera[2].kind == eItemCamKey && camera[2].index == EdCamKeyItem(0, 1) && camera[2].t0_us == 580 * kSecond && camera[2].selected && !camera[1].selected && !camera[3].selected);
	CHECK(camera[4].kind == srmui::eShotThird && camera[4].index == 1 && !camera[4].selected);
	CHECK(lanes[eLaneSpeed].items.size() == 1 && !strcmp(lanes[eLaneSpeed].items[0].label, "0.25x"));
	CHECK(lanes[eLaneRange].items.size() == 1 && lanes[eLaneRange].items[0].t1_us == 1000 * kSecond);
	// A level that is not there says so; a selection that points nowhere does no harm.
	b.m.segments[5].installed = false;
	b.s.sel.keys.push_back(77); b.s.sel.keys.push_back(-3);
	b.s.sel = SEdSelection(); b.s.sel.kind = eSelSpeed; b.s.sel.index = 1;
	srmui::SSpeedKey second = { 1100 * kSecond, 1 };
	b.p.speed.push_back(second);
	EdTimelineBuild(b.s, b.p, b.m, lanes);
	CHECK(!lanes[eLaneSpeed].items[0].selected && lanes[eLaneSpeed].items[1].selected);
	CHECK(strstr(lanes[eLaneSegment].items[5].label, "not installed") != 0 && lanes[eLaneSegment].items[5].colour != lanes[eLaneSegment].items[3].colour);
	// A save 5.1 s before the quick load is not a hard reload.
	b.m.marks[6].t_us = 457200 * kMs - 5100 * kMs;
	EdTimelineBuild(b.s, b.p, b.m, lanes);
	CHECK(Find(lanes[eLaneEvents], eItemHardReload) == 0 && Find(lanes[eLaneEvents], eMarkSaveWritten)->t0_us == 452100 * kMs);
}

static void texts()
{
	char text[160];
	EdTimeText(751416000, 3, false, text, sizeof(text)); CHECK(!strcmp(text, "00:12:31.416"));
	EdTimeText(751999999, 1, true, text, sizeof(text)); CHECK(!strcmp(text, "12:31.9"));
	EdTimeText(10 * kHour + 1, 6, true, text, sizeof(text)); CHECK(!strcmp(text, "10:00:00.000001"));
	EdTimeText(-1500000, 1, true, text, sizeof(text)); CHECK(!strcmp(text, "-00:01.5"));
	CFakeModel m;
	SEdLaneItem item = {};
	item.kind = eMarkSplit; item.index = 5;
	EdEventText(m, item, text, sizeof(text)); CHECK(!strcmp(text, "Split: fox \xB7 00:06:42.300 \xB7 RTA 04:10.550"));
	item.kind = eMarkTimerReset; item.index = 3;
	EdEventText(m, item, text, sizeof(text)); CHECK(strstr(text, "RTA 01:34.500") != 0);
	item.kind = eMarkVidmode; item.index = 0;
	EdEventText(m, item, text, sizeof(text)); CHECK(strstr(text, "RTA") == 0);
	item.kind = eMarkPause; item.index = (int)m.marks.size() - 1;         // behind the finish, in the tail
	EdEventText(m, item, text, sizeof(text)); CHECK(strstr(text, "RTA") == 0 && strstr(text, "not sealed") != 0);
	// Between the reset and the next start no run is on.
	SEdMark after = m.marks[3];
	after.kind = eMarkPause; after.t_us += kSecond;
	m.marks.insert(m.marks.begin() + 4, after);
	item.kind = eMarkPause; item.index = 4;
	EdEventText(m, item, text, sizeof(text)); CHECK(strstr(text, "00:02:29.000") != 0 && strstr(text, "RTA") == 0);
	item.index = (int)m.marks.size() - 1;
	char tiny[8];
	EdEventText(m, item, tiny, sizeof(tiny)); CHECK(strlen(tiny) == 7);
}

static void click_seeks()
{
	SBench b;
	b.At(0, 0);
	CHECK(b.s.map_origin_us == 0 && b.s.map.x0 > 60 && b.s.map.x1 == 1908 && b.X(b.m.info.length_us) < 1908);    // the first view is the whole take
	const float y = b.Y("segment");
	b.Click(b.X(300 * kSecond), y);
	CHECK(b.all.size() == 1 && b.all[0].id == CMD_SEEK && llabs(b.all[0].t - 300 * kSecond) < kSecond);
	// Left of the view is the start, right of the end the end.
	b.Click(5, y); CHECK(b.Last(CMD_SEEK).t == 0);
	b.Click(1915, y); CHECK(b.Last(CMD_SEEK).t == b.m.info.length_us);
	// A press and its release in one frame.
	b.all.clear();
	SInput in = MakeInput(b.X(1000 * kSecond), y, 0);
	in.pressed[0] = in.released[0] = true;
	b.Frame(in);
	b.At(b.X(1000 * kSecond), y);
	CHECK(b.Count(CMD_SEEK) == 1 && llabs(b.Last(CMD_SEEK).t - 1000 * kSecond) < kSecond && b.s.drag.kind == eDragNone);
	// A mark is hit on its own time, whatever pixel of it was clicked.
	b.At(0, 0);                                                          // the view follows the seek before it is set by hand
	b.View(380 * kSecond, 420 * kSecond); b.At(0, 0);
	b.Click(b.X(402300 * kMs) + 4, b.Y("events"));
	CHECK(b.Last(CMD_SEEK).t == 402300 * kMs);
	// One inside the gap stands where the gap is, beside the others of that place, and a click on it goes to where the picture goes on.
	SEdMark waking = {};
	waking.kind = eMarkVidmode; waking.t_us = 1699 * kSecond;
	for (size_t i = 0; i < b.m.marks.size(); ++i) if (b.m.marks[i].kind == eMarkSleepGap) { b.m.marks.insert(b.m.marks.begin() + i, waking); break; }
	b.At(0, 0); b.View(1399 * kSecond, 1700500 * kMs); b.At(0, 0);
	const STextRun* badge = 0;
	for (size_t i = 0; i < b.log.texts.size(); ++i) if (b.log.texts[i].text == "V" && b.log.texts[i].color == kOnAccent) badge = &b.log.texts[i];
	CHECK(badge != 0);
	if (badge) { const float x = badge->x + 3; b.Click(x, b.Y("events")); CHECK(b.Last(CMD_SEEK).t == 1700 * kSecond); }
	CHECK(b.undo_steps == 0);
}

static void ghost_playhead()
{
	SBench b;
	b.At(0, 0);
	const float y = b.Y("segment"), x0 = b.X(300 * kSecond), x1 = b.X(900 * kSecond);
	b.Down(x0, y);
	CHECK(b.s.drag.kind == eDragPlayhead && b.all.empty());
	b.Frame(SBench::Move(x1, y - 400));                                  // the pointer may leave the panel
	CHECK(b.all.empty() && b.s.play.t_us == 100 * kSecond && llabs(b.s.drag.start_t - 900 * kSecond) < kSecond);
	char text[32];
	EdTimeText(b.s.drag.start_t, 3, false, text, sizeof(text));
	CHECK(FindText(b.log, text) && FindText(b.log, "00:01:40.000"));      // ghost and playhead both show their time
	b.Up(x1, y);
	CHECK(b.all.size() == 1 && b.all[0].id == CMD_SEEK && llabs(b.all[0].t - 900 * kSecond) < kSecond);
	// It starts on a shot as well; Esc (the shell drops the drag) leaves everything alone.
	b.all.clear();
	b.Down(b.X(1000 * kSecond), b.Y("camera"));
	b.Frame(SBench::Move(b.X(1200 * kSecond), y));
	CHECK(b.s.drag.kind == eDragPlayhead);
	b.s.drag = SEdDrag();
	b.Frame(SBench::Move(b.X(1300 * kSecond), y));
	b.Up(b.X(1300 * kSecond), y);
	CHECK(b.all.empty() && b.s.drag.kind == eDragNone);
	// Never into a gap.
	b.Down(x0, y); b.Frame(SBench::Move(b.X(1500 * kSecond), y)); b.Up(b.X(1500 * kSecond), y);
	const int64_t t = b.Last(CMD_SEEK).t;
	CHECK(t <= 1400 * kSecond || t >= 1700 * kSecond);
}

static void key_drag()
{
	SBench b;
	b.View(450 * kSecond, 750 * kSecond); b.At(0, 0);
	const float y = b.Y("camera"), x = b.X(580 * kSecond);
	const float px = 300e6f / (b.s.map.x1 - b.s.map.x0);                  // microseconds a pixel
	b.Down(x + 2, y);
	CHECK(b.all.size() == 2 && b.all[0].id == CMD_SHOT_SELECT && b.all[0].i == 0 && b.all[1].id == CMD_KEY_SELECT && b.all[1].i == 1 && b.all[1].f[0] == 0);
	CHECK(b.s.drag.kind == eDragKeys && b.s.drag.index == 1 && b.s.drag.before.shots.size() == 2 && b.s.drag.before.shots[0].path.key[1].t_us == 80 * kSecond);
	b.Frame(SBench::Move(x + 5, y)); CHECK(b.Count(CMD_KEY_NUDGE) == 0);      // three pixels are still a click
	b.Frame(SBench::Move(x + 102, y));
	CHECK(b.Count(CMD_KEY_NUDGE) == 1);
	const int64_t moved = b.p.shots[0].path.key[1].t_us;
	CHECK(fabsf((float)(moved - 80 * kSecond) - 100 * px) < px);           // where it was taken, it stays under the pointer
	b.Frame(SBench::Move(x + 102, y)); CHECK(b.Count(CMD_KEY_NUDGE) == 1);    // no movement, no command
	CHECK(FindTextContaining(b.log, "  +") != 0);
	// Past the neighbour it stops; on the way back it meets the pointer again.
	b.Frame(SBench::Move(b.s.map.x1, y)); b.Frame(SBench::Move(b.s.map.x1, y));
	CHECK(b.p.shots[0].path.key[1].t_us == 200 * kSecond - srmui::kCamKeyGap);
	b.Frame(SBench::Move(x + 102, y));
	CHECK(llabs(b.p.shots[0].path.key[1].t_us - moved) <= 100);            // the way back of the pointer adds up in floats
	// Left Ctrl: a tenth of the way.
	const int64_t slow_from = b.p.shots[0].path.key[1].t_us;
	b.Frame(SBench::Move(x + 202, y, false, true));
	CHECK(fabsf((float)(b.p.shots[0].path.key[1].t_us - slow_from) - 10 * px) < px);
	CHECK(b.undo_steps == 0);
	b.Up(x + 202, y);
	CHECK(b.undo_steps == 1 && b.s.drag.kind == eDragNone && b.Count(CMD_SEEK) == 0);
	// Pressed and let go within one long frame, the pointer somewhere else by the next one: a click, no drag.
	{
		const int64_t was = b.p.shots[0].path.key[1].t_us;
		const float at = b.X(b.p.shots[0].t_first + was);
		const int nudges = b.Count(CMD_KEY_NUDGE), undo = b.undo_steps;
		b.s.sel = SEdSelection();
		SInput both = MakeInput(at, y, 0);
		both.pressed[0] = both.released[0] = true;
		b.At(at, y); b.Frame(both); b.At(at + 40, y); b.At(at + 40, y);
		CHECK(b.s.sel.kind == eSelKeys && b.s.sel.keys.size() == 1 && b.s.sel.keys[0] == 1 && b.s.drag.kind == eDragNone);
		CHECK(b.Count(CMD_KEY_NUDGE) == nudges && b.undo_steps == undo && b.p.shots[0].path.key[1].t_us == was);
	}
	// The first key moves the time of the path; the drag measures demo time and does not run away.
	const float x_first = b.X(500 * kSecond);
	b.Down(x_first, y); b.Frame(SBench::Move(x_first - 50, y)); b.Frame(SBench::Move(x_first - 50, y)); b.Up(x_first - 50, y);
	CHECK(fabsf((float)(b.p.shots[0].t_first - 500 * kSecond) + 50 * px) < px && b.p.shots[0].path.key[0].t_us == 0);
}

static void key_selection()
{
	SBench b;
	b.View(450 * kSecond, 750 * kSecond); b.At(0, 0);
	const float y = b.Y("camera"), x0 = b.X(500 * kSecond), x1 = b.X(580 * kSecond);
	b.Click(x0, y);
	CHECK(b.s.sel.kind == eSelKeys && b.s.sel.keys.size() == 1 && b.s.sel.keys[0] == 0 && b.undo_steps == 0);
	b.Click(x1, y, true);
	CHECK(b.Last(CMD_KEY_SELECT).f[0] == 1 && b.s.sel.keys.size() == 2);
	// A drag of one of them keeps both; a click on one leaves only that one.
	b.all.clear();
	b.Down(x1, y); CHECK(b.all.empty());
	b.Frame(SBench::Move(x1 + 60, y)); b.Up(x1 + 60, y);
	CHECK(b.Count(CMD_KEY_SELECT) == 0 && b.Count(CMD_KEY_NUDGE) >= 1 && b.s.sel.keys.size() == 2 && b.p.shots[0].t_first > 500 * kSecond);
	b.Click(x1 + 60, y);
	CHECK(b.Count(CMD_KEY_SELECT) == 1 && b.s.sel.keys.size() == 1 && b.s.sel.keys[0] == 1);
	// Blocks: a click selects and does not seek.
	b.all.clear();
	b.Click(b.X(640 * kSecond), y);
	CHECK(b.all.size() == 1 && b.all[0].id == CMD_SHOT_SELECT && b.all[0].i == 0);
	b.View(850 * kSecond, 1150 * kSecond); b.At(0, 0);
	b.Click(b.X(1000 * kSecond), y); CHECK(b.Last(CMD_SHOT_SELECT).i == 1);
}

static void speed_key_drag()
{
	SBench b;
	const srmui::SSpeedKey keys[2] = { { 900 * kSecond, 1 }, { 1000 * kSecond, 0.25f } };
	b.p.speed.assign(keys, keys + 2);
	b.View(850 * kSecond, 1150 * kSecond); b.At(0, 0);
	CHECK(FindText(b.log, "0.25x") && FindText(b.log, "1x"));
	const float x = b.X(1000 * kSecond);
	float hit_y = 0;                                                      // the dot lies on the curve: look for it
	for (float y = b.r.y0; y < b.r.y1 && hit_y == 0; y += 2) { b.At(x, y); if (b.HasTip("Speed 0.25x")) hit_y = y; }
	CHECK(hit_y != 0);
	b.all.clear();
	b.Down(x, hit_y);
	CHECK(b.all.size() == 1 && b.all[0].id == CMD_SELECT && b.all[0].i == 1 && b.all[0].f[0] == eSelSpeed && b.s.drag.kind == eDragSpeedKey && b.s.drag.before.speed.size() == 2);
	b.Frame(SBench::Move(x + 100, hit_y)); b.Up(x + 100, hit_y);
	CHECK(llabs(b.p.speed[1].t_us - b.T(x + 100)) < 200 * kMs && b.p.speed[1].v == 0.25f && b.undo_steps == 1);
}

static void range_edge_drag()
{
	SBench b;
	b.At(0, 0);
	const float y = b.Y("range"), x_in = b.X(600 * kSecond), x_out = b.X(1000 * kSecond);
	b.Down(x_in + 3, y);
	CHECK(b.all.size() == 1 && b.all[0].id == CMD_SELECT && b.all[0].i == 0 && b.all[0].f[0] == eSelRange && b.s.drag.kind == eDragRangeIn);
	b.Frame(SBench::Move(x_in + 103, y));
	CHECK(b.Last(CMD_RANGE_IN).i == 0 && llabs(b.p.ranges[0].t_in - b.T(x_in + 100)) < 5 * kMs);
	b.Frame(SBench::Move(x_out + 300, y));                               // the edges never pass each other
	CHECK(b.p.ranges[0].t_in == 1000 * kSecond - srmui::kCamKeyGap);
	b.Up(x_out + 300, y);
	CHECK(b.undo_steps == 1);
	b.p.ranges[0].t_in = 600 * kSecond;
	b.Down(x_out - 2, y); CHECK(b.s.drag.kind == eDragRangeOut);
	b.Frame(SBench::Move(5000, y)); CHECK(b.p.ranges[0].t_out == b.m.info.length_us);
	b.Frame(SBench::Move(-500, y)); CHECK(b.p.ranges[0].t_out == 600 * kSecond + srmui::kCamKeyGap);
	b.Up(-500, y);
	// Two ranges that meet: the side of the pointer decides.
	b.p.ranges[0].t_out = 1000 * kSecond; AddRange(b.p, "r2", 1000 * kSecond, 1200 * kSecond); b.s.sel = SEdSelection();
	b.Down(x_out - 2, y); CHECK(b.s.drag.kind == eDragRangeOut && b.s.drag.index == 0); b.Up(x_out - 2, y);
	b.s.sel = SEdSelection();
	b.Down(x_out + 2, y); CHECK(b.s.drag.kind == eDragRangeIn && b.s.drag.index == 1); b.Up(x_out + 2, y);
	// The bar itself is selected by a click.
	b.all.clear();
	b.Click(b.X(1100 * kSecond), y); CHECK(b.all.size() == 1 && b.all[0].id == CMD_SELECT && b.all[0].i == 1);
	CHECK(b.Count(CMD_SEEK) == 0);
}

static void clusters_open()
{
	SBench b;
	b.At(0, 0);
	// Death and quick load 4.5 s apart are one mark at first; a click opens the view around them.
	const float y = b.Y("events");
	b.At(b.X(1007 * kSecond), y);
	CHECK(b.HasTip("2 events: Death, Quick load"));
	b.Click(b.X(1007 * kSecond), y);
	CHECK(b.all.empty() && b.s.map.ticks_visible < 2406600 * 0.42f);
	for (int i = 0; i < 6; ++i) { b.At(b.X(1004600 * kMs), y); if (b.HasTip("Death: actor died")) break; b.Click(b.X(1007 * kSecond), y); }
	CHECK(b.HasTip("Death: actor died") && b.Count(CMD_SEEK) == 0);
	CHECK(b.X(1009100 * kMs) < b.s.map.x1 && b.X(1004600 * kMs) > b.s.map.x0);
	// Two of one instant stand side by side in every view.
	b.View(805 * kSecond, 815 * kSecond); b.At(0, 0);
	float change_x = 0, split_x = 0;
	for (size_t i = 0; i < b.log.texts.size(); ++i)
	{
		if (b.log.texts[i].color != kOnAccent) continue;
		if (b.log.texts[i].text == "L") change_x = b.log.texts[i].x;
		if (b.log.texts[i].text == "s") split_x = b.log.texts[i].x;
	}
	CHECK(change_x > 0 && split_x - change_x > 8 && split_x - change_x < 40);
}

static void wheel_pan_and_follow()
{
	SBench b;
	b.At(0, 0);
	const float x = 800, y = b.Y("segment");
	const int64_t t = b.T(x);
	SInput in = MakeInput(x, y, 0); in.wheel = 8;
	b.Frame(in);
	CHECK(b.s.map.ticks_visible < 2406600 / 5 && llabs(b.T(x) - t) < kSecond);
	const float visible = b.s.map.ticks_visible;
	in = MakeInput(x, 100, 0); in.wheel = 3;                              // over the world: not ours
	b.Frame(in); CHECK(b.s.map.ticks_visible == visible);
	// The middle button carries the time under the pointer.
	const int64_t grabbed = b.T(x);
	in = MakeInput(x, y, 0); b.Frame(Press(in, 2));
	in = MakeInput(x + 120, y - 300, 0); b.Frame(Hold(in, 2));
	CHECK(llabs(b.T(x + 120) - grabbed) < 10 * kMs && b.s.map.ticks_visible == visible && b.all.empty());
	in = MakeInput(x + 300, y, 0); b.Frame(Release(in, 2)); CHECK(llabs(b.T(x + 120) - grabbed) < 10 * kMs);
	// The playhead is outside now and stands: the view stays. It moves: the view follows.
	b.At(0, 0); CHECK(llabs(b.T(x + 120) - grabbed) < 10 * kMs);
	b.s.play.t_us = 2000 * kSecond;
	b.At(0, 0); CHECK(b.X(2000 * kSecond) > b.s.map.x0 && b.X(2000 * kSecond) < b.s.map.x1);
	b.s.play.t_us = 3 * kSecond;
	b.At(0, 0); CHECK(b.s.map_origin_us == 0);
	// Not during a drag, and the wheel holds still there too.
	b.Down(b.X(100 * kSecond), y);
	b.s.play.t_us = 2000 * kSecond;
	in = SBench::Move(900, y); in.wheel = 2;
	b.Frame(in); CHECK(b.s.map_origin_us == 0 && b.s.map.ticks_visible == visible);
	b.s.drag = SEdDrag();
}

static void film_scale_and_small_panels()
{
	SBench b;
	b.At(0, 0);
	const float lanes_without = b.Y("range");
	CHECK(FindText(b.log, "no shots") == 0);
	const srmui::SSpeedKey keys[2] = { { 900 * kSecond, 1 }, { 1000 * kSecond, 0.25f } };
	b.p.speed.assign(keys, keys + 2);
	b.s.play.t_us = 1200 * kSecond;
	b.At(0, 0);
	srmui::CSpeedMap map; map.Build(keys, 2);
	char text[32];
	EdTimeText(map.FilmOfDemo(1200 * kSecond), 3, false, text, sizeof(text));
	CHECK(FindText(b.log, text) != 0);
	CHECK(b.Y("range") < lanes_without);
	// Every label of the film scale stands where the film has that time.
	const float film_y = b.Y("film"), time_y = b.Y("time");
	int film_labels = 0;
	for (size_t i = 0; i < b.log.texts.size(); ++i)
	{
		const STextRun& t = b.log.texts[i];
		int hours = 0, minutes = 0, seconds = 0;                         // the film is longer than an hour
		if (fabsf(t.y + t.h * 0.5f - film_y) > 3 || t.text.size() != 8 || sscanf(t.text.c_str(), "%d:%d:%d", &hours, &minutes, &seconds) != 3) continue;
		const float wanted = b.X(map.DemoOfFilm((hours * 3600 + minutes * 60 + seconds) * kSecond));
		CHECK(t.x > wanted && t.x - wanted < 12);
		++film_labels;
	}
	CHECK(film_labels >= 5 && film_y > time_y);
	// The curve between two keys: not the speed of either, but the one the film has there.
	{
		b.s.play.t_us = 10 * kSecond; b.At(0, 0);
		b.View(880 * kSecond, 1020 * kSecond); b.At(0, 0);
		const float one = b.X(900 * kSecond), slow = b.X(1000 * kSecond), middle = (one + slow) * 0.5f;
		float y_one = 0, y_slow = 0, y_middle = 0, best = 1e9f;
		const std::vector<SVertex>& v = b.ui.Draw().Vertices();
		const float lane = b.Y("speed");
		for (size_t i = 0; i < v.size(); ++i)
		{
			if (v[i].color != lane_detail::kColourSpeed || fabsf(v[i].y - lane) > 20) continue;
			if (fabsf(v[i].x - one) < 2) y_one = v[i].y;
			if (fabsf(v[i].x - slow) < 2) y_slow = v[i].y;
			if (fabsf(v[i].x - middle) < best) { best = fabsf(v[i].x - middle); y_middle = v[i].y; }
		}
		const float wanted = y_one + (y_slow - y_one) * log2f(map.SpeedAt(950 * kSecond)) / log2f(0.25f);
		CHECK(best < 4 && y_slow > y_one + 8 && fabsf(y_middle - wanted) < 2);
	}
	// No shots and no ranges say so; nothing breaks in a panel without room or in an empty take.
	b.p = SEdProject();
	b.At(0, 0); CHECK(FindText(b.log, "no shots") && FindText(b.log, "no ranges"));
	b.r = MakeRect(0, 1000, 60, 12); b.At(30, 1005); b.At(30, 1005);
	b.r = MakeRect(0, 1000, 0, 0); b.At(30, 1005);
	b.r = MakeRect(0, 880, 1920, 190);
	b.m.segments.clear(); b.m.marks.clear(); b.m.info.length_us = b.m.info.sealed_us = 0; b.s.play.t_us = 0;
	b.At(500, 900); b.Click(700, 900);
	CHECK(b.Last(CMD_SEEK).t == 0);
}

static void gap_names_and_long_takes()
{
	SBench b;
	b.At(0, 0);
	const STextRun* gap = FindText(b.log, "5 min");                       // the folded gap says how long it was, where it is
	CHECK(gap && fabsf(gap->x + gap->w * 0.5f - b.X(1500 * kSecond)) < 2 && fabsf(gap->y + gap->h * 0.5f - b.Y("segment")) < 2);

	// The name of a path shot stands whole above its keys, also where no two of them leave room for it.
	b.p.shots[0].path.key.clear();
	for (int i = 0; i < 9; ++i) b.p.shots[0].path.key.push_back(KeyAt(i * 25 * kSecond));
	b.At(0, 0);
	const STextRun* name = FindText(b.log, "intro");
	CHECK(name != 0);
	const float dots_y = b.Y("camera");
	if (name) CHECK(name->ink.y1 <= dots_y + 4 && TextUnclipped(*name));
	int dots = 0;
	for (size_t i = 0; name && i < b.log.fills.size(); ++i)
		if (b.log.fills[i].color == Mix(lane_detail::kColourShot[0], kWhite, 0.45f)) { ++dots; CHECK(b.log.fills[i].bounds.y0 >= name->ink.y1 - 1); }
	CHECK(dots == 9);

	// A length from a damaged file: ten days are shown, the work of a frame does not grow with the rest.
	const size_t plain = b.ui.Draw().Vertices().size();
	b.p = SEdProject();
	PlainTake(b.m, 1LL << 62);
	b.s.map.ticks_visible = 0;
	b.At(0, 0); b.At(0, 0);
	CHECK(b.ui.Draw().Vertices().size() < plain * 4);
	b.Click(1915, b.Y("segment")); CHECK(b.Last(CMD_SEEK).t == srmui::kCamMaxTime);
}

static SEdMark MarkOf(int kind, int64_t t_us, const char* text)
{
	SEdMark m = {};
	m.kind = kind; m.t_us = t_us;
	snprintf(m.text, sizeof(m.text), "%s", text);
	return m;
}

// A "save loaded" that only repeats a quick load of the same name within 60 s, before or after it, is left out.
static void repeated_loads_left_out()
{
	SBench b;
	b.m.marks.clear();
	b.m.marks.push_back(MarkOf(eMarkSaveLoaded,  50 * kSecond, "a"));              // 50 s before: out
	b.m.marks.push_back(MarkOf(eMarkSaveLoaded,  85 * kSecond, "c"));              // exactly 60 s before: out
	b.m.marks.push_back(MarkOf(eMarkQuickLoad,  100 * kSecond, "a"));
	b.m.marks.push_back(MarkOf(eMarkSaveLoaded, 101 * kSecond, "b"));              // another save: stays
	b.m.marks.push_back(MarkOf(eMarkSaveLoaded, 130 * kSecond, "a"));              // out
	b.m.marks.push_back(MarkOf(eMarkQuickLoad,  145 * kSecond, "c"));
	b.m.marks.push_back(MarkOf(eMarkSaveLoaded, 150 * kSecond, "a"));              // a quick load of another name between: still out
	b.m.marks.push_back(MarkOf(eMarkSaveLoaded, 160 * kSecond + 1, "a"));          // 60 s and a microsecond: stays
	b.m.marks.push_back(MarkOf(eMarkSaveLoaded, 205 * kSecond, "c"));              // exactly 60 s: out
	std::vector<SEdLane> lanes;
	EdTimelineBuild(b.s, b.p, b.m, lanes);
	const std::vector<SEdLaneItem>& items = lanes[eLaneEvents].items;
	std::vector<int> kept;
	for (size_t i = 0; i < items.size(); ++i) kept.push_back(items[i].index);
	CHECK((kept == std::vector<int>{ 2, 3, 5, 7 }));
}

// Many marks cost a frame no more when quick loads are among them.
static double BuildMs(const SBench& b, int times)
{
	double best = 1e9;
	std::vector<SEdLane> lanes;
	for (int i = 0; i < times; ++i)
	{
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		EdTimelineBuild(b.s, b.p, b.m, lanes);
		best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
	}
	return best;
}
static void many_marks()
{
	SBench loads, none;
	loads.m.marks.clear(); none.m.marks.clear();
	const int n = 65536;                                         // the limit of E.12
	for (int k = 0; k < n; ++k)
	{
		const int64_t t = 60 * kSecond + (int64_t)k * 2500 * kSecond / n;
		loads.m.marks.push_back(MarkOf(k % 9 == 8 ? eMarkQuickLoad : 1 + k % 16, t, "quick_1"));
		none.m.marks.push_back(MarkOf(k % 9 == 8 ? eMarkPause : 1 + k % 16, t, "quick_1"));
	}
	const double with = BuildMs(loads, 3), without = BuildMs(none, 3);
	printf("  %d marks: %.1f ms with quick loads, %.1f ms without\n", n, with, without);
	CHECK(with < without * 2 + 3);
}

// Film labels stand a label's width apart, also beside a folded gap and where the film runs slow.
static void film_labels_keep_apart()
{
	SBench b;
	const srmui::SSpeedKey keys[] = { { 700 * kSecond, 1 }, { 760 * kSecond, 0.25f }, { 900 * kSecond, 0.25f }, { 960 * kSecond, 1 }, { 1900 * kSecond, 1 }, { 2000 * kSecond, 4 } };
	b.p.speed.assign(keys, keys + 6);
	b.At(0, 0); b.At(0, 0);
	const float film_y = b.Y("film"), wide = b.ui.Draw().TextWidth(eFontSmall, "00:00.00");
	const Color label = WithAlpha(Mix(lane_detail::kColourSpeed, kWhite, 0.4f), 0.8f);
	float last = -1e9f;
	int labels = 0;
	for (size_t i = 0; i < b.log.texts.size(); ++i)
	{
		const STextRun& t = b.log.texts[i];
		if (fabsf(t.y + t.h * 0.5f - film_y) > 3 || t.color != label || !strchr(t.text.c_str(), ':')) continue;    // not the playhead's bubble
		if (!(t.x - last >= wide)) printf("  %s at %.0f, %.0f after the last, %.0f wanted\n", t.text.c_str(), t.x, t.x - last, wide);
		CHECK(t.x - last >= wide);
		last = t.x; ++labels;
	}
	CHECK(labels >= 5);
}

// The ruler of any view is short work: no label outside, none over another, whatever the gap and the length.
static void ruler_labels_keep_apart()
{
	SBench b;
	b.m.info.length_us = b.m.info.sealed_us = 10 * kHour;
	b.m.segments.resize(7);
	b.m.segments[6].t1_us = 8 * kHour;
	SEdSegment rest = {}; rest.kind = eSegLevel; rest.installed = true; rest.t0_us = 8 * kHour; rest.t1_us = 10 * kHour;
	b.m.segments.push_back(rest);
	const int64_t widths[] = { 20 * kMs, 150 * kMs, 2 * kSecond, 33 * kSecond, 500 * kSecond, kHour / 2 };
	for (int w = 0; w < 6; ++w)
	{
		b.View(1400 * kSecond - widths[w] / 2, 8 * kHour + widths[w] / 2);
		b.At(0, 0);
		float last = -1e9f, row = -1;
		int labels = 0;
		for (size_t i = 0; i < b.log.texts.size(); ++i)
		{
			const STextRun& t = b.log.texts[i];
			if (t.color != kTextDim || t.text.size() < 5 || t.text[2] != ':') continue;
			if (row < 0) row = t.y;
			CHECK(t.y == row && t.x >= last && t.x >= b.s.map.x0 && t.x + t.w <= b.s.map.x1);
			last = t.x + t.w; ++labels;
		}
		CHECK(labels >= 1 && labels <= 25);
	}
}

static std::vector<SEdCmd> BarFrame(CContext& ui, const SEdState& s, const SInput& in, const SRect& r, SDrawLog* log)
{
	std::vector<SEdCmd> out;
	if (log) *log = SDrawLog();
	ui.BeginFrame(in, &g_atlas);
	ui.Draw().SetLog(log);
	EdTransportBar(ui, r, s, out);
	ui.EndFrame();
	return out;
}

static void transport_bar()
{
	SEdState s = {};
	s.play.speed = 1; s.play.direction = 1; s.play.t_us = 7 * kSecond;
	CContext ui;
	SDrawLog log;
	const SRect r = MakeRect(0, 840, 1920, 32);
	std::vector<SEdCmd> got;
	double time = 0;
	for (float x = 4; x < 1920; x += 6)                                  // a click every few pixels along the bar
	{
		SInput in = MakeInput(x, 856, time += 0.1); BarFrame(ui, s, in, r, &log);
		in = MakeInput(x, 856, time += 0.1); BarFrame(ui, s, Press(in), r, 0);
		in = MakeInput(x, 856, time += 0.1);
		const std::vector<SEdCmd> out = BarFrame(ui, s, Release(in), r, 0);
		CHECK(out.size() <= 1);
		if (out.empty()) continue;
		if (got.empty() || got.back().id != out[0].id || got.back().i != out[0].i) got.push_back(out[0]);
	}
	const struct { EEdCmd id; int i; } wanted[] = { { CMD_HOME, 0 }, { CMD_STEP, -1 }, { CMD_PLAY, 0 }, { CMD_STEP, 1 }, { CMD_END, 0 }, { CMD_SPEED_STEP, -3 }, { CMD_SPEED_STEP, -2 },
		{ CMD_SPEED_STEP, -1 }, { CMD_SPEED_STEP, 1 }, { CMD_SPEED_STEP, 2 }, { CMD_SPEED_STEP, 3 }, { CMD_LOOP, 0 }, { CMD_RANGE_IN, -1 }, { CMD_RANGE_OUT, -1 }, { CMD_RENDER_DIALOG, 0 }, { CMD_CHECK, 0 } };
	const size_t n = sizeof(wanted) / sizeof(wanted[0]);
	CHECK(got.size() == n);
	for (size_t i = 0; i < n && i < got.size(); ++i) CHECK(got[i].id == wanted[i].id && got[i].i == wanted[i].i);
	for (size_t i = 0; i < got.size(); ++i) if (got[i].id == CMD_RANGE_IN || got[i].id == CMD_RANGE_OUT) CHECK(got[i].t == 7 * kSecond);
	BarFrame(ui, s, MakeInput(0, 0, time), r, &log);
	CHECK(FindText(log, "F5") && FindText(log, "F6") && !FindText(log, "playing backwards"));
	s.play.playing = true; s.play.direction = -1;
	BarFrame(ui, s, MakeInput(0, 0, time), r, &log); CHECK(FindText(log, "playing backwards"));
	// With no room the middle goes, the two ends stay.
	BarFrame(ui, s, MakeInput(0, 0, time), MakeRect(0, 840, 460, 32), &log); CHECK(FindText(log, "Render") && !FindText(log, "0.25"));
	CHECK(EdPlaySpeedIndex(1) == 3 && EdPlaySpeedIndex(0.3f) == 1 && EdPlaySpeedIndex(100) == 6 && EdPlaySpeedIndex(0) == 0);
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);          // the arithmetic of the game
#endif
	MakeFakeAtlas(g_atlas);
	run("axis_folds_gaps", axis_folds_gaps);
	run("pixels_and_time_over_ten_hours", pixels_and_time_over_ten_hours);
	run("zoom_keeps_the_anchor_and_the_limits", zoom_keeps_the_anchor_and_the_limits);
	run("lanes_from_model_and_project", lanes_from_model_and_project);
	run("texts", texts);
	run("click_seeks", click_seeks);
	run("ghost_playhead", ghost_playhead);
	run("key_drag", key_drag);
	run("key_selection", key_selection);
	run("speed_key_drag", speed_key_drag);
	run("range_edge_drag", range_edge_drag);
	run("clusters_open", clusters_open);
	run("wheel_pan_and_follow", wheel_pan_and_follow);
	run("film_scale_and_small_panels", film_scale_and_small_panels);
	run("gap_names_and_long_takes", gap_names_and_long_takes);
	run("ruler_labels_keep_apart", ruler_labels_keep_apart);
	run("transport_bar", transport_bar);
	run("repeated_loads_left_out", repeated_loads_left_out);
	run("many_marks", many_marks);
	run("film_labels_keep_apart", film_labels_keep_apart);
	return finish();
}
