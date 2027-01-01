// Standalone unit test of the TAS editor's panels: layout, top bar, outline, menu and toasts (not
// part of any vcxproj). Build:
//   build_test.bat tas_panels_test      (writes intermediate\tas_tests_bin\tas_panels_test.exe)
// Every test drives a context with synthetic input over the fake atlas of tas_test_util.h and the
// fake model of tas_fake_model.h. The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "../TASScriptGrammar.h"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasEdLayout.inl"
#include "ui/TasEdTopBar.inl"
#include "ui/TasEdOutline.inl"
#include "core/TasEdElements.inl"
#include "ui/TasEdMenu.inl"
#include "ui/TasEdInspector.inl"
#include "ui/TasEdPalette.inl"
#include "ui/TasUiAtlas.inl"
#include "ui/TasUiGdiFont.inl"          // last: it brings <windows.h> and its macros
#include <map>
#include "tas_fake_model.h"
#include "tas_test_util.h"
#include "tas_real_atlas.h"          // RealAtlas: the preview tool's atlas through GDI

using namespace tased;
using namespace tased::ui;
using namespace tas_test;

static SAtlas g_atlas;

// A fake model whose status, script name and read-only state the test sets.
class CStatusModel : public CFakeModel {
public:
	SStatusView status;
	std::string name;
	bool normal_start;
	CStatusModel() : normal_start(false) { CFakeModel::Status(status); }
	explicit CStatusModel(const std::string& text) : CFakeModel(text), normal_start(false) { CFakeModel::Status(status); }
	virtual void Status(SStatusView& out) const { out = status; }
	virtual void Info(SInfoView& out) const { CFakeModel::Info(out); if (!name.empty()) out.script_key = name; if (normal_start) out.early_start = false; }
};

static bool Overlap(const SRect& a, const SRect& b)
{
	if (Width(a) <= 0 || Height(a) <= 0 || Width(b) <= 0 || Height(b) <= 0) return false;
	return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}
static bool Inside(const SRect& r, float w, float h) { return r.x0 >= 0 && r.y0 >= 0 && r.x1 <= w && r.y1 <= h; }
static bool Empty(const SRect& r) { return Width(r) <= 0 || Height(r) <= 0; }

static SInput SizedInput(float x, float y, double time, float w, float h)
{
	SInput in = MakeInput(x, y, time);
	in.screen_w = w; in.screen_h = h; in.scale = DrawScale(h, 1);
	return in;
}
// The same at a draw scale of its own.
static SInput ScaledInput(float x, float y, double time, float w, float h, float scale) { SInput in = SizedInput(x, y, time, w, h); in.scale = scale; return in; }

// ---------------------------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------------------------
static void layout_reference()
{
	SViewState view; DefaultViewState(view);
	SPanelRects r;
	LayoutPanels(1920, 1080, 1, view, true, r);
	CHECK(same(r.top_bar, 0, 0, 1920, 44));
	CHECK(same(r.outline, 12, 56, 272, 814));            // the timeline is 126 high (fix round 1 of Task 6): 24 above the mockup's numbers
	CHECK(same(r.inspector, 1568, 56, 1908, 814));
	CHECK(same(r.palette, 12, 826, 1908, 934));
	CHECK(same(r.timeline, 12, 942, 1908, 1068));
	CHECK(same(r.world, 284, 44, 1556, 814));
	CHECK(same(r.toasts, 364, 56, 1556, 256));
	CHECK((r.toasts.x0 + r.toasts.x1) * 0.5f == 960);            // centred on the screen
}

static void layout_720_no_overlap()
{
	for (int mask = 0; mask < 32; ++mask)
	{
		SViewState view; DefaultViewState(view);
		view.show_outline = (mask & 1) != 0; view.show_inspector = (mask & 2) != 0; view.show_palette = (mask & 4) != 0;
		view.panels_hidden = (mask & 8) != 0;
		const bool selected = (mask & 16) != 0;
		const float sizes[3][2] = { { 1280, 720 }, { 1920, 1080 }, { 960, 540 } };
		for (int s = 0; s < 3; ++s)
		{
			const float w = sizes[s][0], h = sizes[s][1];
			SPanelRects r;
			LayoutPanels(w, h, DrawScale(h, 1), view, selected, r);
			const SRect* panels[6] = { &r.top_bar, &r.outline, &r.inspector, &r.palette, &r.timeline, &r.world };
			for (int a = 0; a < 6; ++a)
			{
				CHECK(Inside(*panels[a], w, h));
				CHECK(Width(*panels[a]) >= 0 && Height(*panels[a]) >= 0);
				for (int b = a + 1; b < 5; ++b) CHECK(!Overlap(*panels[a], *panels[b]));        // the world may lie behind the panels' gaps only: it is checked below
			}
			CHECK(Width(r.world) > 0 && Height(r.world) > 0);
			CHECK(!Overlap(r.world, r.outline) && !Overlap(r.world, r.inspector) && !Overlap(r.world, r.palette) && !Overlap(r.world, r.timeline));
			CHECK(!Overlap(r.toasts, r.top_bar) && !Overlap(r.toasts, r.outline) && !Overlap(r.toasts, r.inspector) && Inside(r.toasts, w, h));
			CHECK(Overlap(r.toasts, r.world) || Empty(r.toasts));
		}
	}
}

static void layout_hidden_panels_free_the_world()
{
	SViewState view; DefaultViewState(view);
	SPanelRects full, r;
	LayoutPanels(1920, 1080, 1, view, true, full);

	LayoutPanels(1920, 1080, 1, view, false, r);                 // nothing selected: no inspector
	CHECK(Empty(r.inspector)); CHECK(r.world.x1 == 1920); CHECK(same(r.outline, full.outline.x0, full.outline.y0, full.outline.x1, full.outline.y1));

	view.show_outline = false;
	LayoutPanels(1920, 1080, 1, view, true, r);
	CHECK(Empty(r.outline)); CHECK(r.world.x0 == 0); CHECK(r.world.x1 == full.world.x1);

	DefaultViewState(view); view.show_palette = false;
	LayoutPanels(1920, 1080, 1, view, true, r);
	CHECK(Empty(r.palette)); CHECK(r.outline.y1 == 930 && r.inspector.y1 == 930 && r.world.y1 == 930);     // down to the timeline, a gap above it
	CHECK(r.timeline.y0 == 942);

	DefaultViewState(view); view.show_inspector = false;
	LayoutPanels(1920, 1080, 1, view, true, r);
	CHECK(Empty(r.inspector)); CHECK(r.world.x1 == 1920);

	DefaultViewState(view); view.panels_hidden = true;
	LayoutPanels(1920, 1080, 1, view, true, r);
	CHECK(same(r.top_bar, 0, 0, 1920, 44));
	CHECK(Empty(r.outline) && Empty(r.inspector) && Empty(r.palette) && Empty(r.timeline));
	CHECK(same(r.world, 0, 44, 1920, 1080));
}

// ---------------------------------------------------------------------------------------------
// The chips and the speed chip
// ---------------------------------------------------------------------------------------------
static SStatusView Status(EPathStatus status)
{
	SStatusView s;
	s.status = status; s.tick = 412; s.horizon = eHorizonEnd; s.simulated_percent = 37; s.unvouched_from = UINT_MAX;
	s.verify = eVerifyNever; s.verify_tick = UINT_MAX;
	return s;
}

static void chip_texts()
{
	std::string text; Color color; EIcon icon;
	SStatusView s = Status(eStatusSimulating);
	PredictionChipText(s, text, color, icon); CHECK(text == "SIMULATING 37 %" && color == kAccent);
	s = Status(eStatusPredicted);
	PredictionChipText(s, text, color, icon); CHECK(text == "PREDICTED" && color == kAccent && icon == eIconCheck);
	s = Status(eStatusPredictedTo); s.tick = 402; s.reason = "wait never resolves";
	PredictionChipText(s, text, color, icon); CHECK(text == "PREDICTED to tick 402: wait never resolves" && color == kWarning);
	s.reason.clear();
	PredictionChipText(s, text, color, icon); CHECK(text == "PREDICTED to tick 402");
	s = Status(eStatusPredicted); s.unvouched_from = 250;
	PredictionChipText(s, text, color, icon); CHECK(text == "PREDICTED, unvouched from tick 250" && color == kWarning);
	s = Status(eStatusStale); s.reason = "script changed";
	PredictionChipText(s, text, color, icon); CHECK(text == "STALE: script changed" && color == kError && icon == eIconError);

	s = Status(eStatusPredicted);
	VerifyChipText(s, text, color, icon); CHECK(text == "NOT VERIFIED" && color == kTextDim);
	s.verify = eVerifyVerified;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED" && color == kVerified);
	s.verify = eVerifyVerifiedAlone;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (alone)" && color == kVerified);
	s.verify = eVerifyVerifiedStored;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (stored)" && color == kVerified);
	s.verify = eVerifyVerifiedLockstepOnly;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (lockstep only)" && color == kVerified && icon == eIconCheck);
	s.verify = eVerifyVerifiedStoredLockstepOnly;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (lockstep only)" && color == kVerified && icon == eIconCheck);
	s.verify = eVerifyDiffers; s.verify_tick = 777;
	VerifyChipText(s, text, color, icon); CHECK(text == "DIFFERS at tick 777" && color == kError);
	// A verdict of the fast pace says so (fix round 3 of plan 1 Task 12, P2).
	s.verify_fast = true;
	VerifyChipText(s, text, color, icon); CHECK(text == "DIFFERS at tick 777 (fast pace)" && color == kError);
	CHECK(topbar_detail::VerifyStateLength(s, text) == strlen("DIFFERS at tick 777"));
	s.verify = eVerifyVerified;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (fast pace)" && color == kVerified);
	CHECK(topbar_detail::VerifyStateLength(s, text) == strlen("VERIFIED"));
	s.verify = eVerifyVerifiedAlone;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (alone, fast pace)" && color == kVerified);
	s.verify = eVerifyVerifiedStored;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (stored, fast pace)" && color == kVerified);
	s.verify = eVerifyNever;
	VerifyChipText(s, text, color, icon); CHECK(text == "NOT VERIFIED" && color == kTextDim);
	// Verify within blast spread (design 2026-12-08-tas-grenade-prediction, N18): one pair of brackets with the other suffixes.
	s.verify_fast = false; s.verify_blast = true;
	s.verify = eVerifyVerified;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (within blast spread)" && color == kVerified && icon == eIconCheck);
	CHECK(topbar_detail::VerifyStateLength(s, text) == strlen("VERIFIED"));
	s.verify = eVerifyVerifiedAlone;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (alone, within blast spread)" && color == kVerified);
	CHECK(topbar_detail::VerifyStateLength(s, text) == strlen("VERIFIED"));
	s.verify = eVerifyVerifiedLockstepOnly;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (lockstep only, within blast spread)" && color == kVerified);
	s.verify_fast = true;
	s.verify = eVerifyVerified;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (within blast spread, fast pace)" && color == kVerified);
	CHECK(topbar_detail::VerifyStateLength(s, text) == strlen("VERIFIED"));
	s.verify = eVerifyVerifiedAlone;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED (alone, within blast spread, fast pace)" && color == kVerified);
	s.verify = eVerifyDiffers; s.verify_tick = 521;     // a flag a DIFFERS never carries changes nothing there
	VerifyChipText(s, text, color, icon); CHECK(text == "DIFFERS at tick 521 (fast pace)" && color == kError);
	s.verify_fast = false; s.verify_blast = false;
	s.verify = eVerifyVerified;
	VerifyChipText(s, text, color, icon); CHECK(text == "VERIFIED" && color == kVerified);
	CHECK(topbar_detail::VerifyStateLength(s, text) == strlen("VERIFIED"));

	// The reason's UTF-8 reaches the toolkit as Windows-1251.
	s = Status(eStatusStale); s.reason = "\xC2\xB7 \xD0\x9F";
	PredictionChipText(s, text, color, icon); CHECK(text == "STALE: \xB7 \xCF");

	// A drag's text held back (Task 18 of plan 2): whatever the session said, the chip says that the
	// path waits for the drag's end.
	s = Status(eStatusPredicted); s.verify = eVerifyVerified; s.held = true;
	PredictionChipText(s, text, color, icon); CHECK(text == "WAITS FOR THE DRAG'S END" && color == kTextDim && icon == eIconCount);
	s = Status(eStatusSimulating); s.held = true;
	PredictionChipText(s, text, color, icon); CHECK(text == "WAITS FOR THE DRAG'S END");
}

static void speed_chip_cycles()
{
	std::string t;
	SpeedChipText(0.1f, t); CHECK(t == "0.1x");
	SpeedChipText(0.25f, t); CHECK(t == "0.25x");
	SpeedChipText(0.5f, t); CHECK(t == "0.5x");
	SpeedChipText(1.f, t); CHECK(t == "1x");
	SpeedChipText(4.f, t); CHECK(t == "4x");
	SpeedChipText(0.f, t); CHECK(t == "max");
	float v = 0.1f;
	const float expected[] = { 0.25f, 0.5f, 1.f, 2.f, 4.f, 0.f, 0.1f };
	for (int i = 0; i < 7; ++i) { v = NextPlaySpeed(v); CHECK(v == expected[i]); }
	CHECK(NextPlaySpeed(3.f) == 4.f);                            // a speed that is not on the list goes to the next one up
	CHECK(NextPlaySpeed(9.f) == 0.f);
}

static void utf8_to_cp1251()
{
	std::string out;
	Utf8ToCp1251("yaw -35 \xC2\xB7 W D", out); CHECK(out == "yaw -35 \xB7 W D");
	Utf8ToCp1251("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82", out); CHECK(out == "\xCF\xF0\xE8\xE2\xE5\xF2");
	Utf8ToCp1251("a\xE2\x80\xA6", out); CHECK(out == "a\x85");
	Utf8ToCp1251("\xF0\x9F\x98\x80x", out); CHECK(out == "?x");
	Utf8ToCp1251("\xC3\xA9", out); CHECK(out == "?");            // a Latin-1 letter the code page lacks
}

// ---------------------------------------------------------------------------------------------
// The top bar
// ---------------------------------------------------------------------------------------------
struct SRig
{
	CContext c;
	CStatusModel model;
	SViewState view;
	std::vector<SNodeView> nodes;
	SRig() { DefaultViewState(view); BuildNodeViews(model, nodes); }
	explicit SRig(const std::string& text) : model(text) { DefaultViewState(view); BuildNodeViews(model, nodes); }
	SFrameContext Frame() { SFrameContext f = { &c, &model, &view, &nodes }; return f; }
};

static void CollectTopBar(const STopBarRects& t, const SRect* out[19])
{
	const SRect* all[19] = { &t.name, &t.to_start, &t.step_back, &t.play, &t.step_forward, &t.to_end, &t.stop, &t.loop, &t.speed, &t.tick, &t.prediction, &t.verification,
	                         &t.snap, &t.camera, &t.verify, &t.live, &t.save, &t.undo, &t.redo };
	for (int i = 0; i < 19; ++i) out[i] = all[i];
}

static void CheckTopBarFits(float w, float h, const SStatusView& status, bool* out_detail = 0, float* out_prediction_width = 0)
{
	SRig rig;
	rig.model.status = status;
	const SRect bar = MakeRect(0, 0, w, Snap(44 * DrawScale(h, 1)));
	rig.c.BeginFrame(SizedInput(5, 500, 0, w, h), &g_atlas);
	SFrameContext f = rig.Frame();
	STopBarRects t; TopBarLayout(f, bar, t);
	rig.c.EndFrame();
	const SRect* all[19]; CollectTopBar(t, all);
	for (int a = 0; a < 19; ++a)
	{
		CHECK(Width(*all[a]) > 0 && Height(*all[a]) > 0);
		CHECK(Inside(*all[a], w, h));
		CHECK(all[a]->y0 >= bar.y0 && all[a]->y1 <= bar.y1);
		for (int b = a + 1; b < 19; ++b) { CHECK(!Overlap(*all[a], *all[b])); }
	}
	CHECK(!Overlap(t.menu, t.redo) && !Overlap(t.menu, t.undo) && !Overlap(t.menu, t.save) && !Overlap(t.menu, t.live) && !Overlap(t.menu, t.verify));
	CHECK(!Overlap(t.menu, t.snap) && !Overlap(t.menu, t.camera) && !Overlap(t.redo, t.undo) && !Overlap(t.undo, t.save));
	CHECK(t.verification.x1 <= t.snap.x0);                       // the left half ends before the right half begins
	if (out_detail) *out_detail = t.tick_detail;
	if (out_prediction_width) *out_prediction_width = Width(t.prediction);
}

static void topbar_fits_720()
{
	SStatusView plain = Status(eStatusPredicted);
	SStatusView longest = Status(eStatusPredictedTo);
	longest.tick = 123456; longest.reason = "the wait for the gate near the generator never resolves on this route";
	longest.verify = eVerifyDiffers; longest.verify_tick = 123456;
	bool detail = true; float prediction_w = 0, plain_w = 0;
	CheckTopBarFits(1280, 720, plain, &detail, &plain_w);
	CHECK(!detail);                                              // the small text is dropped first at 1280 by 720
	CheckTopBarFits(1280, 720, longest, &detail, &prediction_w);
	CHECK(!detail);
	CHECK(prediction_w > 0);
	CheckTopBarFits(1920, 1080, plain, &detail, &plain_w);
	CHECK(detail);                                               // the full bar has room for it
	CheckTopBarFits(1920, 1080, longest, &detail, &prediction_w);
	CheckTopBarFits(1600, 900, longest);
	CheckTopBarFits(1024, 576, plain);
}

static void topbar_shortens_chips_with_a_tooltip()
{
	SStatusView longest = Status(eStatusPredictedTo);
	longest.reason = "the wait for the gate near the generator never resolves on this route";
	float narrow = 0, wide = 0;
	bool detail = false;
	CheckTopBarFits(1280, 720, longest, 0, &narrow);
	CheckTopBarFits(1920, 1080, longest, &detail, &wide);
	CHECK(narrow > 0);
	// The read-out keeps its small text at 1920 by 1080 while the long chip is shortened (Task 18 of
	// plan 2, the play test's P14: the chip gives up its width before the tick length goes).
	CHECK(detail);
	{
		SRig full;
		full.c.BeginFrame(SizedInput(5, 500, 0, 1920, 1080), &g_atlas);
		std::string text; Color color; EIcon icon;
		PredictionChipText(longest, text, color, icon);
		const float whole = topbar_detail::ChipW(full.c, text, icon != eIconCount);
		full.c.EndFrame();
		CHECK(wide < whole);
	}
	// The chip's full text is the tooltip while the pointer rests on it.
	SRig rig;
	rig.model.status = longest;
	const float w = 1280, h = 720;
	const SRect bar = MakeRect(0, 0, w, Snap(44 * DrawScale(h, 1)));
	STopBarRects t;
	rig.c.BeginFrame(SizedInput(5, 500, 0, w, h), &g_atlas);
	{ SFrameContext f = rig.Frame(); TopBarLayout(f, bar, t); }
	rig.c.EndFrame();
	const float px = (t.prediction.x0 + t.prediction.x1) * 0.5f, py = (t.prediction.y0 + t.prediction.y1) * 0.5f;
	for (int frame = 0; frame < 2; ++frame)
	{
		rig.c.BeginFrame(SizedInput(px, py, 1 + frame, w, h), &g_atlas);
		SFrameContext f = rig.Frame(); TopBar(f, bar);
		rig.c.EndFrame();
	}
	CHECK(rig.c.TooltipText() == "PREDICTED to tick " + std::to_string((unsigned long long)longest.tick) + ": " + longest.reason);
}

// Clicks the centre of a rectangle of the top bar (hover, press, release); returns the action of
// the release frame.
static ETopBarAction ClickTopBar(SRig& rig, const SRect& bar, float w, float h, SRect STopBarRects::* member)
{
	STopBarRects t;
	rig.c.BeginFrame(SizedInput(5, 500, 0, w, h), &g_atlas);
	{ SFrameContext f = rig.Frame(); TopBarLayout(f, bar, t); }
	rig.c.EndFrame();
	const SRect target = t.*member;
	const float x = (target.x0 + target.x1) * 0.5f, y = (target.y0 + target.y1) * 0.5f;
	ETopBarAction result = eTopNone;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = SizedInput(x, y, 1 + frame * 0.1, w, h);
		if (frame == 1) Press(in);
		if (frame == 2) Hold(in);
		if (frame == 3) Release(in);
		rig.c.BeginFrame(in, &g_atlas);
		SFrameContext f = rig.Frame();
		const ETopBarAction a = TopBar(f, bar);
		rig.c.EndFrame();
		if (frame < 3) CHECK(a == eTopNone);
		else result = a;
	}
	return result;
}

static void topbar_click_returns_action()
{
	const SRect bar = MakeRect(0, 0, 1920, 44);
	struct SCase { SRect STopBarRects::* member; ETopBarAction action; };
	const SCase cases[] = {
		{ &STopBarRects::to_start, eTopToStart }, { &STopBarRects::step_back, eTopStepBack }, { &STopBarRects::play, eTopPlayPause },
		{ &STopBarRects::step_forward, eTopStepForward }, { &STopBarRects::to_end, eTopToEnd }, { &STopBarRects::stop, eTopStop },
		{ &STopBarRects::loop, eTopLoop }, { &STopBarRects::speed, eTopCycleSpeed }, { &STopBarRects::verification, eTopVerify },
		{ &STopBarRects::snap, eTopCycleSnap }, { &STopBarRects::camera, eTopCycleCamera }, { &STopBarRects::verify, eTopVerify },
		{ &STopBarRects::live, eTopLiveRun }, { &STopBarRects::save, eTopSave }, { &STopBarRects::menu, eTopMenu },
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
	{
		ResetPanelState();
		SRig rig;
		CHECK(ClickTopBar(rig, bar, 1920, 1080, cases[i].member) == cases[i].action);
	}
	// Undo and redo act only when the model can: the fake has nothing to undo yet.
	{
		SRig rig;
		CHECK(!rig.model.CanUndo());
		CHECK(ClickTopBar(rig, bar, 1920, 1080, &STopBarRects::undo) == eTopNone);
		CHECK(ClickTopBar(rig, bar, 1920, 1080, &STopBarRects::redo) == eTopNone);
	}
	// The play button reads the model: a playing model shows pause, and the click is the same action.
	{
		SRig rig;
		rig.model.Play(1.f);
		CHECK(ClickTopBar(rig, bar, 1920, 1080, &STopBarRects::play) == eTopPlayPause);
	}
	// The click at 1280 by 720 too.
	{
		SRig rig;
		const SRect small_bar = MakeRect(0, 0, 1280, 29);
		CHECK(ClickTopBar(rig, small_bar, 1280, 720, &STopBarRects::play) == eTopPlayPause);
	}
}

static void topbar_menu_press_that_closed_the_menu_does_not_reopen_it()
{
	ResetPanelState();
	SRig rig;
	const SRect bar = MakeRect(0, 0, 1920, 44);
	STopBarRects t;
	rig.c.BeginFrame(MakeInput(5, 500, 0), &g_atlas);
	{ SFrameContext f = rig.Frame(); TopBarLayout(f, bar, t); }
	rig.c.EndFrame();
	const float x = (t.menu.x0 + t.menu.x1) * 0.5f, y = (t.menu.y0 + t.menu.y1) * 0.5f;
	rig.view.menu_open = true;
	ETopBarAction last = eTopNone;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(x, y, 1 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Hold(in);
		if (frame == 3) Release(in);
		rig.c.BeginFrame(in, &g_atlas);
		SFrameContext f = rig.Frame();
		last = TopBar(f, bar);
		MainMenuPopup(f);
		rig.c.EndFrame();
	}
	CHECK(!rig.view.menu_open);
	CHECK(last == eTopNone);
}

// ---------------------------------------------------------------------------------------------
// The outline
// ---------------------------------------------------------------------------------------------
const float kOutlineRows0 = 92, kOutlineStep = 46;               // at the reference size: the first row's top and the step between rows
static float RowY(int index) { return kOutlineRows0 + kOutlineStep * index + 22; }
static SRect OutlineRect() { SViewState v; DefaultViewState(v); SPanelRects r; LayoutPanels(1920, 1080, 1, v, true, r); return r.outline; }

static int OutlineFrame(SRig& rig, const SInput& in, int& from, int& to)
{
	rig.c.BeginFrame(in, &g_atlas);
	SFrameContext f = rig.Frame();
	const int clicked = OutlinePanel(f, OutlineRect(), from, to);
	rig.c.EndFrame();
	return clicked;
}

// The caption's button (a square at its right end) sets the flag the shell reads; the rows stay where they were.
static void outline_caption_button_sets_the_script_text_flag()
{
	ResetPanelState();
	SRig rig;
	int from = 0, to = 0;
	const SRect o = OutlineRect();
	const float bx = o.x1 - 20, by = o.y0 + 24;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(bx, by, 1 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Hold(in);
		if (frame == 3) Release(in);
		const int clicked = OutlineFrame(rig, in, from, to);
		CHECK(clicked == -1);
		CHECK(PanelState().script_text_clicked == (frame == 3));
	}
	PanelState().script_text_clicked = false;
	// A click on a row leaves the flag alone; the first row is where it was.
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(100, RowY(0), 2 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Hold(in);
		if (frame == 3) Release(in);
		const int clicked = OutlineFrame(rig, in, from, to);
		if (frame == 3) CHECK(clicked == 0);
	}
	CHECK(!PanelState().script_text_clicked);
}

static void outline_click_selects()
{
	ResetPanelState();
	SRig rig;
	CHECK(rig.nodes.size() == 10);
	int from = 0, to = 0;
	const float x = 100;
	for (int pick = 0; pick < 10; pick += 3)
	{
		int result = -2;
		for (int frame = 0; frame < 4; ++frame)
		{
			SInput in = MakeInput(x, RowY(pick), 1 + pick + frame * 0.1);
			if (frame == 1) Press(in);
			if (frame == 2) Hold(in);
			if (frame == 3) Release(in);
			const int clicked = OutlineFrame(rig, in, from, to);
			if (frame < 3) CHECK(clicked == -1);
			else result = clicked;
		}
		CHECK(result == rig.nodes[pick].node);                   // the row's node, not its position
		CHECK(from == -1 && to == -1);
	}
	// A click in the gap under the caption or past the last row selects nothing.
	int result = -2;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(x, 800, 10 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Hold(in);
		if (frame == 3) Release(in);
		result = OutlineFrame(rig, in, from, to);
	}
	CHECK(result == -1);
	// The pointer's row is the view's hot node.
	SInput in = MakeInput(x, RowY(4), 20);
	OutlineFrame(rig, in, from, to);
	CHECK(rig.view.hot_node == rig.nodes[4].node);
	in = MakeInput(x, 800, 21);
	OutlineFrame(rig, in, from, to);
	CHECK(rig.view.hot_node == -1);
}

// Presses on row `row`, moves to y, releases there; returns what the release frame reported.
static int DragRow(SRig& rig, int row, float to_y, int& from, int& to, bool release = true)
{
	int clicked = -2;
	const float x = 100;
	for (int frame = 0; frame < 5; ++frame)
	{
		SInput in = MakeInput(x, frame < 3 ? RowY(row) : to_y, 1 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame >= 2 && frame <= 3) Hold(in);
		if (frame == 4) { if (release) Release(in); else Hold(in); }
		clicked = OutlineFrame(rig, in, from, to);
	}
	return clicked;
}

static void outline_drag_reorders()
{
	ResetPanelState();
	SRig rig;
	int from = 0, to = 0;
	// Row 3 dropped between rows 6 and 7: after row 6.
	int clicked = DragRow(rig, 3, kOutlineRows0 + kOutlineStep * 7 - 2, from, to);
	CHECK(from == rig.nodes[3].node && to == rig.nodes[6].node);
	CHECK(clicked == -1);                                        // a drop is not a click
	// The next frame reports nothing.
	{
		SInput in = MakeInput(100, 400, 5);
		OutlineFrame(rig, in, from, to);
		CHECK(from == -1 && to == -1);
	}
	// Dropped in the same place (after the row above it, or after itself): nothing to report.
	DragRow(rig, 3, kOutlineRows0 + kOutlineStep * 3 - 2, from, to); CHECK(from == -1 && to == -1);
	DragRow(rig, 3, kOutlineRows0 + kOutlineStep * 4 - 2, from, to); CHECK(from == -1 && to == -1);
	// Dropped above the first row: after the start row, never before it.
	DragRow(rig, 5, 60, from, to); CHECK(from == rig.nodes[5].node && to == rig.nodes[0].node);
	// Dropped below the last row, inside the panel: after the last row.
	DragRow(rig, 2, 800, from, to); CHECK(from == rig.nodes[2].node && to == rig.nodes.back().node);
	// The start row does not move.
	DragRow(rig, 0, 600, from, to); CHECK(from == -1 && to == -1);
	// A small movement of the pointer is a click, not a drag.
	{
		int result = -2;
		for (int frame = 0; frame < 4; ++frame)
		{
			SInput in = MakeInput(100, RowY(4) + (frame >= 2 ? 2.f : 0.f), 8 + frame * 0.1);
			if (frame == 1) Press(in);
			if (frame == 2) Hold(in);
			if (frame == 3) Release(in);
			const int r = OutlineFrame(rig, in, from, to);
			if (frame == 3) result = r;
		}
		CHECK(result == rig.nodes[4].node && from == -1 && to == -1);
	}
}

static void outline_row_texts_and_markers()
{
	ResetPanelState();
	SRig rig;
	int from, to;
	rig.view.selected_nodes.push_back(rig.nodes[3].node);
	rig.c.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
	{ SFrameContext f = rig.Frame(); OutlinePanel(f, OutlineRect(), from, to); }
	rig.c.EndFrame();
	CHECK(ListIsValid(rig.c.Draw()));
	// The panel blocks the world under it.
	rig.c.BeginFrame(MakeInput(100, 300, 1), &g_atlas);
	{ SFrameContext f = rig.Frame(); OutlinePanel(f, OutlineRect(), from, to); }
	rig.c.EndFrame();
	CHECK(rig.c.MouseTaken());
	// A row that was not reached shows "missed": its tick is never a number.
	std::vector<SNodeView> rows = rig.nodes;
	rows[5].reached = false; rows[5].tick = -1;
	rig.nodes = rows;
	rig.c.BeginFrame(MakeInput(5, 5, 2), &g_atlas);
	{ SFrameContext f = rig.Frame(); OutlinePanel(f, OutlineRect(), from, to); }
	rig.c.EndFrame();
	bool has_error = false;
	for (size_t i = 0; i < rig.c.Draw().Vertices().size(); ++i) if (rig.c.Draw().Vertices()[i].color == kError) has_error = true;
	CHECK(has_error);
	// More rows than fit: the panel scrolls and stays valid.
	rig.nodes.clear();
	for (int i = 0; i < 60; ++i) { SNodeView v = rows[i % rows.size()]; v.node = i + 1; rig.nodes.push_back(v); }
	rig.c.BeginFrame(MakeInput(100, 300, 3), &g_atlas);
	{ SFrameContext f = rig.Frame(); OutlinePanel(f, OutlineRect(), from, to); }
	rig.c.EndFrame();
	CHECK(ListIsValid(rig.c.Draw()));
	for (size_t i = 0; i < rig.c.Draw().Vertices().size(); ++i) { const SVertex& v = rig.c.Draw().Vertices()[i]; CHECK(v.y <= OutlineRect().y1 + 16 + 1); }
}

// ---------------------------------------------------------------------------------------------
// Menu and toasts
// ---------------------------------------------------------------------------------------------
static void main_menu_returns_the_item()
{
	ResetPanelState();
	SRig rig;
	// Closed: nothing is drawn.
	rig.c.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
	{ SFrameContext f = rig.Frame(); CHECK(MainMenuPopup(f) == eMenuNone); }
	rig.c.EndFrame();
	CHECK(rig.c.Overlay().Vertices().empty());

	const float x = 1920 - 12 - 160 + 80;
	// The model has no work range end: "Remove work range end" is not listed. "Import marker zones as gates"
	// follows "Clear script (keep start)" (plan 3 Task 24). "Export script" follows Save.
	const EMenuAction expected[12] = { eMenuResume, eMenuSave, eMenuExportScript, eMenuSaveExit, eMenuExitNoSave, eMenuClearScript, eMenuImportMarkers, eMenuSetWorkEnd, eMenuDuplicateVariant, eMenuAssignSave, eMenuSettings, eMenuMainMenu };
	for (int item = 0; item < 12; ++item)
	{
		rig.view.menu_open = true;
		const float y = 44.f + 6 + 4 + 30 * item + 15;
		EMenuAction got = eMenuNone;
		for (int frame = 0; frame < 5; ++frame)
		{
			SInput in = MakeInput(x, y, 1 + item * 2 + frame * 0.1);
			if (frame == 2) Press(in);
			if (frame == 3) Hold(in);
			if (frame == 4) Release(in);
			rig.c.BeginFrame(in, &g_atlas);
			SFrameContext f = rig.Frame();
			const EMenuAction a = MainMenuPopup(f);
			rig.c.EndFrame();
			if (frame < 4) CHECK(a == eMenuNone && rig.view.menu_open);
			else got = a;
		}
		CHECK(got == expected[item]);
		CHECK(!rig.view.menu_open);                              // choosing closes it
	}
	// Esc closes it; a press elsewhere closes it too.
	rig.view.menu_open = true;
	SInput in = MakeInput(500, 500, 40); Key(in, eKeyEscape);
	rig.c.BeginFrame(in, &g_atlas);
	{ SFrameContext f = rig.Frame(); CHECK(MainMenuPopup(f) == eMenuNone); }
	rig.c.EndFrame();
	CHECK(!rig.view.menu_open);
	rig.view.menu_open = true;
	in = MakeInput(500, 500, 41); Press(in);
	rig.c.BeginFrame(in, &g_atlas);
	{ SFrameContext f = rig.Frame(); CHECK(MainMenuPopup(f) == eMenuNone); }
	rig.c.EndFrame();
	CHECK(!rig.view.menu_open);
}

// While the last save was refused for a change of the file outside the editor, "Save over the outside
// change" follows Save.
static void main_menu_offers_the_save_over()
{
	ResetPanelState();
	SRig rig;
	rig.model.outside_changed = true;
	const float x = 1920 - 12 - 40;
	const EMenuAction expected[5] = { eMenuResume, eMenuSave, eMenuSaveOver, eMenuExportScript, eMenuSaveExit };
	for (int item = 0; item < 5; ++item)
	{
		rig.view.menu_open = true;
		const float y = 44.f + 6 + 4 + 30 * item + 15;
		EMenuAction got = eMenuNone;
		for (int frame = 0; frame < 5; ++frame)
		{
			SInput in = MakeInput(x, y, 1 + item * 2 + frame * 0.1);
			if (frame == 2) Press(in);
			if (frame == 3) Hold(in);
			if (frame == 4) Release(in);
			rig.c.BeginFrame(in, &g_atlas);
			SFrameContext f = rig.Frame();
			const EMenuAction a = MainMenuPopup(f);
			rig.c.EndFrame();
			if (frame == 4) got = a;
		}
		CHECK(got == expected[item]);
	}
}

static bool ToastsShown(SRig& rig, double now)
{
	rig.c.BeginFrame(MakeInput(5, 5, now), &g_atlas);
	{ SFrameContext f = rig.Frame(); ToastLayer(f, MakeRect(364, 56, 1192, 200), now); }
	rig.c.EndFrame();
	return !rig.c.Overlay().Vertices().empty();
}

static void toasts_last_three_seconds_errors_six()
{
	ResetPanelState();
	SRig rig;
	CHECK(!ToastsShown(rig, 10));                                // nothing pending
	rig.model.PushToast("Path updated", 0);
	ToastsShown(rig, 10.0);                                      // pulled; it starts to slide in (nothing is visible yet)
	CHECK(ToastsShown(rig, 10.1));
	CHECK(ToastsShown(rig, 11.5));
	CHECK(ToastsShown(rig, 13.1));                               // slid in (0.18 s) and stayed 3 s
	CHECK(!ToastsShown(rig, 13.5));                              // gone: 3 s after it slid in, 0.18 s fade
	ResetPanelState();
	rig.model.PushToast("Cannot save", 3);
	ToastsShown(rig, 20.0);
	CHECK(ToastsShown(rig, 20.1));
	CHECK(ToastsShown(rig, 23.5));                               // an info toast would have gone by now
	CHECK(ToastsShown(rig, 26.1));
	CHECK(!ToastsShown(rig, 26.5));
	// Both at once: the info toast goes first and the error one stays.
	ResetPanelState();
	rig.model.PushToast("Saved", 1); rig.model.PushToast("Cannot save", 3);
	ToastsShown(rig, 30.0);
	CHECK(PanelState().toast_texts.size() == 2);
	ToastsShown(rig, 33.6);
	CHECK(PanelState().toast_texts.size() == 1 && PanelState().toast_texts[0] == "Cannot save");
	// At most kToastMax are kept: the oldest go.
	ResetPanelState();
	for (int i = 0; i < 8; ++i) rig.model.PushToast("Toast", 0);
	ToastsShown(rig, 40.0);
	CHECK((int)PanelState().toast_texts.size() == kToastMax);
}

static void toasts_widget_per_toast_duration()
{
	// One toast with its own stay: shown at 3 s when it stays 6 s, gone when it stays 1 s.
	for (int pass = 0; pass < 2; ++pass)
	{
		CContext c;
		std::vector<std::string> texts(1, "toast"); std::vector<Color> dots(1, kAccent); std::vector<double> started(1, 0.0);
		std::vector<float> stay(1, pass == 0 ? 6.f : 1.f);
		c.BeginFrame(MakeInput(5, 5, 3.0), &g_atlas);
		Toasts(c, MakeRect(0, 0, 800, 300), texts, dots, started, &stay);
		c.EndFrame();
		CHECK(c.Overlay().Vertices().empty() == (pass == 1));
	}
	// Without a list of stays the toolkit's kToastSeconds holds.
	CContext c;
	std::vector<std::string> texts(1, "toast"); std::vector<Color> dots(1, kAccent); std::vector<double> started(1, 0.0);
	c.BeginFrame(MakeInput(5, 5, kToastSeconds - 0.5), &g_atlas);
	Toasts(c, MakeRect(0, 0, 800, 300), texts, dots, started);
	c.EndFrame();
	CHECK(!c.Overlay().Vertices().empty());
}

// ---------------------------------------------------------------------------------------------
// What the panels draw, read from the draw lists' logs
// ---------------------------------------------------------------------------------------------
// The longest texts of chip_texts, both chips at once.
static SStatusView LongestStatus()
{
	SStatusView s = Status(eStatusPredictedTo);
	s.tick = 402; s.reason = "wait never resolves";
	s.verify = eVerifyDiffers; s.verify_tick = 777;
	return s;
}

// The text as drawn is the full one, or its beginning followed by the ellipsis.
static bool ShownAs(const std::string& drawn, const std::string& full)
{
	if (drawn == full) return true;
	if (drawn.empty() || drawn[drawn.size() - 1] != '\x85') return false;
	const std::string head = drawn.substr(0, drawn.size() - 1);
	return !head.empty() && full.compare(0, head.size(), head) == 0;
}

// A text that starts with prefix and lies inside r (its glyphs in r and in its clip).
static const STextRun* TextStartingIn(const SDrawLog& log, const std::string& prefix, const SRect& r)
{
	for (size_t i = 0; i < log.texts.size(); ++i)
		if (log.texts[i].text.compare(0, prefix.size(), prefix) == 0 && TextInside(log.texts[i], r)) return &log.texts[i];
	return 0;
}

// An edit of the demo: the last timer counts one step less. The model is then dirty and can undo.
static void MakeDirty(CFakeModel& model)
{
	const SDocument& doc = model.Document();
	int item = -1;
	for (size_t i = 0; i < doc.items.size(); ++i) if (doc.items[i].kind == eItemWait && doc.items[i].info.opcode == tasg::opWaitPH) item = (int)i;
	CHECK(item >= 0);
	char text[32];
	snprintf(text, sizeof(text), "waitPH(%d)", (int)doc.items[item].info.value - 1);
	CHECK(model.Apply(MakeEdit(eEditSetItem, item, 0, 0, 0.f, text)));
}

// One frame of the top bar with a log of what it draws; returns the layout it drew with.
static STopBarRects TopBarFrame(SRig& rig, SDrawLog& log, const SAtlas* atlas, float w, float h, float scale, float mx = 5, float my = 500, double time = 1)
{
	const SRect bar = MakeRect(0, 0, w, TopBarHeight(scale));
	SInput in = MakeInput(mx, my, time);
	in.screen_w = w; in.screen_h = h; in.scale = scale;
	rig.c.Draw().SetLog(&log);
	rig.c.BeginFrame(in, atlas);
	SFrameContext f = rig.Frame();
	STopBarRects t; TopBarLayout(f, bar, t);
	TopBar(f, bar);
	rig.c.EndFrame();
	return t;
}

// The screens and interface scales the game is played at; it draws at height / 1080 times the
// interface scale (tas_editor_ui_scale).
static const float kScreens[9][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 1024 }, { 1366, 768 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 } };
static const float kUiScales[4] = { 0.5f, 1, 1.5f, 2 };
static float GameScale(float h, float ui) { return DrawScale(h, ui); }

// The actions of the top bar's widgets and the menu entry that stands in for each while the bar
// leaves the widget out. An entry that ends with a space is the start of the text (a state follows).
struct SBarAction { SRect STopBarRects::* rect; ETopBarAction action; const char* entry; };
static const SBarAction kBarActions[] = {
	{ &STopBarRects::to_start, eTopToStart, "To start" }, { &STopBarRects::step_back, eTopStepBack, "Step back" }, { &STopBarRects::play, eTopPlayPause, "Play" },
	{ &STopBarRects::step_forward, eTopStepForward, "Step forward" }, { &STopBarRects::to_end, eTopToEnd, "To end" },
	{ &STopBarRects::stop, eTopStop, "Stop: back to where play began" }, { &STopBarRects::loop, eTopLoop, "Loop the selection: " },
	{ &STopBarRects::verify, eTopVerify, "Verify" }, { &STopBarRects::live, eTopLiveRun, "Live run: watch it in real time" }, { &STopBarRects::save, eTopSave, "Save" },
	{ &STopBarRects::undo, eTopUndo, "Undo" }, { &STopBarRects::redo, eTopRedo, "Redo" }, { &STopBarRects::snap, eTopCycleSnap, "Snap: " },
	{ &STopBarRects::camera, eTopCycleCamera, "Camera: " }, { &STopBarRects::speed, eTopCycleSpeed, "Play speed: " },
};
static const int kBarActionCount = (int)(sizeof(kBarActions) / sizeof(kBarActions[0]));

static const STextRun* MenuEntry(const SDrawLog& log, const char* entry)
{
	const size_t n = strlen(entry);
	for (size_t i = 0; i < log.texts.size(); ++i)
	{
		const std::string& t = log.texts[i].text;
		if (t == entry || (n > 0 && entry[n - 1] == ' ' && t.compare(0, n, entry) == 0 && t.size() > n)) return &log.texts[i];
	}
	return 0;
}

// A frame of the top bar and the open main menu, the menu's drawing logged; returns the menu's choice.
static EMenuAction BarAndMenuFrame(SRig& rig, SDrawLog& menu_log, const SAtlas* atlas, SInput in)
{
	rig.view.menu_open = true;
	rig.c.Draw().SetLog(0);
	rig.c.Overlay().SetLog(&menu_log);
	rig.c.BeginFrame(in, atlas);
	SFrameContext f = rig.Frame();
	TopBar(f, MakeRect(0, 0, in.screen_w, TopBarHeight(in.scale)));
	const EMenuAction a = MainMenuPopup(f);
	rig.c.EndFrame();
	rig.c.Overlay().SetLog(0);
	return a;
}

// A rig with the longest chip texts, a forty-character name and an edit (undo is possible, redo not).
static void LongestRig(SRig& rig)
{
	rig.model.status = LongestStatus();
	rig.model.name = "a_script_name_of_forty_characters_long_x";
	MakeDirty(rig.model);
}

// The inspector with a gate, a timer or a strafe jump selected, and the palette on each tab, at one
// size: the widgets of each panel do not meet and no text leaves its widget. A text is whole inside
// its clip and lies inside every widget box it meets (a caption meets none); no two texts meet.
// Widget boxes are the fills logged inside the panel that are neither the panel's own fill, its
// shadow, its line nor see-through. The dial (exempt) is one widget: its needle and knob cross its
// value by design. A text cut at the edge of a scroll view (views: the frame's scroll regions) is
// partly scrolled out and is not looked at; every other cut text is a fault. Two widget boxes either
// nest (a chip's close disc, a scroll bar's thumb) or do not meet. The fade of a scroll view (fills
// in the panel's colour at any opacity) is panel, not a widget box. With out_failures the function
// counts its failures there instead of checking them (for a case that must fail).
static bool PanelText(const STextRun& t) { return (t.color >> 24) && !t.text.empty(); }
static bool WidgetBox(const SFillRun& f, const SRect& panel, const SRect& exempt)
{
	if (!(f.color >> 24) || (f.color & 0x00FFFFFF) == (kPanelFill & 0x00FFFFFF) || (f.color & 0x00FFFFFF) == (kShadow & 0x00FFFFFF) || f.color == kPanelLine) return false;
	return BoxInside(f.bounds, panel) && !(!Empty(exempt) && BoxInside(f.bounds, exempt));
}

// The text is cut by its clip on a side where the clip's edge is an edge of a scroll view.
static bool CutByScrollView(const STextRun& t, const std::vector<SRect>& views)
{
	for (size_t v = 0; v < views.size(); ++v)
	{
		const SRect& s = views[v];
		if (t.ink.y0 < t.clip.y0 && fabsf(t.clip.y0 - s.y0) <= 1.f) return true;
		if (t.ink.y1 > t.clip.y1 && fabsf(t.clip.y1 - s.y1) <= 1.f) return true;
		if (t.ink.x0 < t.clip.x0 && fabsf(t.clip.x0 - s.x0) <= 1.f) return true;           // a row that scrolls sideways (the palette's tiles)
		if (t.ink.x1 > t.clip.x1 && fabsf(t.clip.x1 - s.x1) <= 1.f) return true;
	}
	return false;
}

static int CheckPanelWidgets(const SDrawLog& log, const SRect& panel, const SRect& exempt, const char* what, const std::vector<SRect>& views, int* out_failures = 0)
{
	int checked = 0;
	const int failed_before = g_test_fail;
	std::vector<const STextRun*> texts;
	for (size_t i = 0; i < log.texts.size(); ++i)
	{
		const STextRun& t = log.texts[i];
		const bool scrolled_out = !TextUnclipped(t) && CutByScrollView(t, views);
		if (PanelText(t) && BoxesMeet(t.ink, panel) && !scrolled_out) texts.push_back(&t);
	}
	std::vector<SRect> boxes;
	for (size_t k = 0; k < log.fills.size(); ++k) if (WidgetBox(log.fills[k], panel, exempt)) boxes.push_back(log.fills[k].bounds);
	for (size_t a = 0; a < boxes.size(); ++a)
		for (size_t b = a + 1; b < boxes.size(); ++b)
		{
			const bool ok = !BoxesMeet(boxes[a], boxes[b]) || BoxInside(boxes[a], boxes[b]) || BoxInside(boxes[b], boxes[a]);
			CHECK(ok);
			if (!ok) printf("  ... boxes %g,%g..%g,%g and %g,%g..%g,%g meet (%s)\n", boxes[a].x0, boxes[a].y0, boxes[a].x1, boxes[a].y1, boxes[b].x0, boxes[b].y0, boxes[b].x1, boxes[b].y1, what);
		}
	for (size_t i = 0; i < texts.size(); ++i)
	{
		const STextRun& t = *texts[i];
		++checked;
		bool ok = TextUnclipped(t) && BoxInside(t.ink, panel);
		for (size_t k = 0; k < log.fills.size(); ++k)
		{
			const SFillRun& f = log.fills[k];
			if (!WidgetBox(f, panel, exempt) || !BoxesMeet(f.bounds, t.ink)) continue;
			if (!BoxInside(t.ink, f.bounds)) { ok = false; printf("  ... \"%s\" (%s) meets a box %g,%g..%g,%g it is not inside\n", t.text.c_str(), what, f.bounds.x0, f.bounds.y0, f.bounds.x1, f.bounds.y1); break; }
		}
		for (size_t j = i + 1; j < texts.size(); ++j)
			if (BoxesMeet(t.ink, texts[j]->ink)) { ok = false; printf("  ... \"%s\" meets \"%s\" (%s)\n", t.text.c_str(), texts[j]->text.c_str(), what); }
		if (!out_failures && (!TextUnclipped(t) || !BoxInside(t.ink, panel))) printf("  ... \"%s\" (%s) at %g,%g..%g,%g is cut (clip %g,%g..%g,%g) or leaves its panel\n", t.text.c_str(), what, t.ink.x0, t.ink.y0, t.ink.x1, t.ink.y1, t.clip.x0, t.clip.y0, t.clip.x1, t.clip.y1);
		if (out_failures) { if (!ok) ++*out_failures; }
		else CHECK(ok);
	}
	if (out_failures) { *out_failures += g_test_fail - failed_before; g_test_fail = failed_before; }
	return checked;
}

// The largest lift row of the inspector (plan Task 6): four key buttons, four numbers, four switches.
static const char* const kLiftAccelScript =
	"[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_test\r\n\r\n"
	"[script_event]\r\ntas_strafebot 0;+crouch;+forward;waitPH(60);\r\nliftprimer(forward, back);\r\nliftaccel(back+moveright, 11.635, floor=0.62, cap=16, final=20);\r\nliftexit();\r\nwaitPH(5);\r\n";

static void CheckInspectorAndPalette(const SAtlas* atlas, float w, float h, float scale)
{
	for (int pick = 0; pick < 4; ++pick)
	{
		ResetPanelState();
		SRig rig_demo;
		SRig rig_lift(kLiftAccelScript);
		SRig& rig = pick == 3 ? rig_lift : rig_demo;
		rig.model.Seek(412);
		rig.view.palette_tab = pick * 3 % eTabCount;
		for (size_t i = 0; i < rig.nodes.size(); ++i)
		{
			const SNodeView& v = rig.nodes[i];
			const bool want = pick == 0 ? (!v.is_jump && v.title == "Gate") : pick == 1 ? (!v.is_jump && v.title.compare(0, 5, "Timer") == 0)
				: pick == 2 ? (v.is_jump && v.strafed) : (!v.is_jump && v.title.compare(0, 13, "Lift accel to") == 0);
			if (want && rig.view.selected_nodes.empty()) rig.view.selected_nodes.push_back(v.node);
		}
		CHECK(!rig.view.selected_nodes.empty());
		SPanelRects r; LayoutPanels(w, h, scale, rig.view, true, r);
		SDrawLog log;
		rig.c.Draw().SetLog(&log);
		SDragPayload drag = { false, -1, 0, 0 };
		for (int frame = 0; frame < 2; ++frame)
		{
			log.texts.clear(); log.fills.clear();
			SInput in = ScaledInput(5, h - 5, 20 + frame, w, h, scale);
			rig.c.BeginFrame(in, atlas);
			SFrameContext f = rig.Frame();
			int clicked = -1;
			if (!Empty(r.palette)) PalettePanel(f, r.palette, drag, clicked);
			if (!Empty(r.inspector)) InspectorPanel(f, r.inspector, &drag);
			rig.c.EndFrame();
		}
		rig.c.Draw().SetLog(0);
		static const char* const kPicks[4] = { "gate", "timer", "strafe jump", "lift accel" };
		const int failed_before = g_test_fail;
		const std::vector<SRect> views = rig.c.Toolkit().scroll_views;
		if (!Empty(r.inspector)) CHECK(CheckPanelWidgets(log, r.inspector, PanelState().ins_dial, kPicks[pick], views) >= 3);
		// The lift row at 720 and at 1080 (interface scale 1): all fourteen controls drawn (ceiling y and the lazy switch included), each inside the panel.
		if (pick == 3 && !Empty(r.inspector))
		{
			CHECK(PanelState().ins_lift_rects.size() == 14);
			if ((h == 720 || h == 1080) && scale == GameScale(h, 1))
				for (size_t i = 0; i < PanelState().ins_lift_rects.size(); ++i)
				{
					const bool inside = BoxInside(PanelState().ins_lift_rects[i], r.inspector);
					CHECK(inside);
					if (!inside) printf("  ... lift control %s leaves the inspector\n", PanelState().ins_lift_names[i].c_str());
				}
		}
		if (!Empty(r.palette)) CHECK(CheckPanelWidgets(log, r.palette, SRect(), "palette", views) >= 3);
		if (g_test_fail != failed_before) printf("  ... inspector of the %s, palette tab %d\n", kPicks[pick], rig.view.palette_tab);
	}
}

static void topbar_never_overlaps()
{
	printf("  (top bar measured with the %s font metrics)\n", RealAtlas(1) ? "real (GDI, Segoe UI Semibold)" : "fake");
	for (int s = 0; s < 9; ++s)
		for (int u = 0; u < 4; ++u)
		{
			const float w = kScreens[s][0], h = kScreens[s][1], scale = GameScale(h, kUiScales[u]);
			const SAtlas* atlas = RealAtlas(scale) ? RealAtlas(scale) : &g_atlas;
			ResetPanelState();
			SRig rig;
			LongestRig(rig);
			SDrawLog log;
			const STopBarRects t = TopBarFrame(rig, log, atlas, w, h, scale);
			const int failed_before = g_test_fail;
			const SRect bar = MakeRect(0, 0, w, TopBarHeight(scale));
			const SRect* all[20] = { &t.name, &t.to_start, &t.step_back, &t.play, &t.step_forward, &t.to_end, &t.stop, &t.loop, &t.speed, &t.tick, &t.prediction, &t.verification,
			                         &t.snap, &t.camera, &t.verify, &t.live, &t.save, &t.undo, &t.redo, &t.menu };
			CHECK(!Empty(t.menu) && !Empty(t.play));
			for (int a = 0; a < 20; ++a)
			{
				if (Empty(*all[a])) continue;
				CHECK(BoxInside(*all[a], bar));
				for (int b = a + 1; b < 20; ++b) CHECK(!Overlap(*all[a], *all[b]));
			}
			// Every text is whole (inside its clip) and lies in one of the widgets.
			for (size_t i = 0; i < log.texts.size(); ++i)
			{
				const STextRun& run = log.texts[i];
				if (!(run.color >> 24) || run.text.empty()) continue;
				CHECK(TextUnclipped(run) && BoxInside(run.ink, bar));
				bool in_widget = false;
				for (int a = 0; a < 20; ++a) if (!Empty(*all[a]) && BoxInside(run.ink, *all[a])) in_widget = true;
				CHECK(in_widget);
			}
			// The chips' state words are never cut.
			if (!Empty(t.prediction)) CHECK(TextStartingIn(log, "PREDICTED to tick 402", t.prediction) != 0);
			if (!Empty(t.verification)) CHECK(TextStartingIn(log, "DIFFERS at tick 777", t.verification) != 0);
			// What the bar leaves out is in the menu.
			SDrawLog menu_log;
			BarAndMenuFrame(rig, menu_log, atlas, ScaledInput(5, h - 5, 2, w, h, scale));
			for (int k = 0; k < kBarActionCount; ++k)
				if (Empty(t.*kBarActions[k].rect)) CHECK(MenuEntry(menu_log, kBarActions[k].entry) != 0);
			// The open menu's entries are whole, and so is a toast in the band of this size.
			int entries = 0;
			for (size_t i = 0; i < menu_log.texts.size(); ++i)
				if ((menu_log.texts[i].color >> 24) && !menu_log.texts[i].text.empty()) { ++entries; CHECK(TextUnclipped(menu_log.texts[i])); }
			CHECK(entries >= 9);
			SViewState view; DefaultViewState(view);
			SPanelRects panels; LayoutPanels(w, h, scale, view, true, panels);
			SDrawLog toast_log;
			rig.c.Overlay().SetLog(&toast_log);
			rig.model.PushToast("Cannot save: the script file is read-only", 3);
			for (int frame = 0; frame < 2; ++frame)
			{
				SInput in = ScaledInput(5, 5, 10 + frame, w, h, scale);
				rig.c.BeginFrame(in, atlas);
				{ SFrameContext f = rig.Frame(); ToastLayer(f, panels.toasts, in.time); }
				rig.c.EndFrame();
			}
			rig.c.Overlay().SetLog(0);
			int toasts = 0;
			for (size_t i = 0; i < toast_log.texts.size(); ++i)
				if ((toast_log.texts[i].color >> 24) && !toast_log.texts[i].text.empty()) { ++toasts; CHECK(TextUnclipped(toast_log.texts[i])); }
			CHECK(toasts >= 1);
			CheckInspectorAndPalette(atlas, w, h, scale);
			if (g_test_fail != failed_before) printf("  ... at %g by %g, interface scale %g (draw scale %g)\n", w, h, kUiScales[u], scale);
		}
}

// A click on the menu's entry for a widget the bar left out returns that widget's action (redo,
// which the model cannot do, is dimmed and does nothing).
static void topbar_left_out_actions_are_in_the_menu()
{
	const float sizes[2][3] = { { 1920, 1080, 2 }, { 800, 600, 1 } };
	for (int s = 0; s < 2; ++s)
	{
		const float w = sizes[s][0], h = sizes[s][1], scale = GameScale(h, sizes[s][2]);
		const SAtlas* atlas = RealAtlas(scale) ? RealAtlas(scale) : &g_atlas;
		int left_out = 0;
		for (int k = 0; k < kBarActionCount; ++k)
		{
			ResetPanelState();
			SRig rig;
			LongestRig(rig);
			SDrawLog log;
			const STopBarRects t = TopBarFrame(rig, log, atlas, w, h, scale);
			if (!Empty(t.*kBarActions[k].rect)) continue;
			++left_out;
			SDrawLog menu_log;
			BarAndMenuFrame(rig, menu_log, atlas, ScaledInput(5, h - 5, 2, w, h, scale));
			const STextRun* entry = MenuEntry(menu_log, kBarActions[k].entry);
			CHECK(entry != 0);
			if (!entry) { printf("  ... %s missing at %g by %g\n", kBarActions[k].entry, w, h); continue; }
			const float x = entry->x + entry->w * 0.5f, y = entry->y + entry->h * 0.5f;
			const int failed_before = g_test_fail;
			const bool dimmed = kBarActions[k].action == eTopRedo;
			CHECK((entry->color == kTextOff) == dimmed);
			EMenuAction got = eMenuNone;
			for (int frame = 0; frame < 4; ++frame)
			{
				SInput in = ScaledInput(x, y, 3 + frame * 0.1, w, h, scale);
				if (frame == 1) Press(in);
				if (frame == 2) Hold(in);
				if (frame == 3) Release(in);
				SDrawLog ignored;
				const EMenuAction a = BarAndMenuFrame(rig, ignored, atlas, in);
				if (frame == 3) got = a;
			}
			if (dimmed) CHECK(got == eMenuNone);
			else CHECK(got != eMenuNone && TopBarActionOf(got) == kBarActions[k].action);
			if (g_test_fail != failed_before) printf("  ... %s at %g by %g\n", kBarActions[k].entry, w, h);
		}
		CHECK(left_out > 0);
		// The steps before leaving out: at 800 by 600 the bar has taken them all.
		if (s == 1)
		{
			ResetPanelState();
			SRig rig; LongestRig(rig);
			SDrawLog log;
			const STopBarRects t = TopBarFrame(rig, log, atlas, w, h, scale);
			CHECK(!t.tick_detail && !t.tick_seconds && t.icon_chips && t.in_menu && t.speed_number);
		}
	}
}

// A live run (fix round 2 of Task 14, D3): the prediction's chip says LIVE RUN and the play button
// is the run's stop button (its tooltip), whose click is play or pause; afterwards both are back.
static bool LogHas(const SDrawLog& log, const char* text)
{
	for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text == text) return true;
	return false;
}

static void topbar_shows_a_live_run()
{
	const float w = 1920, h = 1080, scale = GameScale(h, 1);
	const SRect bar = MakeRect(0, 0, w, TopBarHeight(scale));
	ResetPanelState();
	SRig rig;
	rig.model.SetSessionTiming(true);
	SDrawLog log;
	STopBarRects t = TopBarFrame(rig, log, &g_atlas, w, h, scale);
	CHECK(!LogHas(log, "LIVE RUN"));
	rig.model.LiveRun(0);
	CHECK(rig.model.LiveRunning());
	t = TopBarFrame(rig, log, &g_atlas, w, h, scale);
	CHECK(LogHas(log, "LIVE RUN"));
	const float x = (t.play.x0 + t.play.x1) * 0.5f, y = (t.play.y0 + t.play.y1) * 0.5f;
	TopBarFrame(rig, log, &g_atlas, w, h, scale, x, y, 2);
	TopBarFrame(rig, log, &g_atlas, w, h, scale, x, y, 3);
	CHECK(rig.c.TooltipText() == "Stop the live run");
	CHECK(ClickTopBar(rig, bar, w, h, &STopBarRects::play) == eTopPlayPause);
	rig.model.Pause();
	rig.model.FrameTick();
	CHECK(!rig.model.LiveRunning());
	TopBarFrame(rig, log, &g_atlas, w, h, scale, x, y, 4);
	TopBarFrame(rig, log, &g_atlas, w, h, scale, x, y, 5);
	CHECK(!LogHas(log, "LIVE RUN"));
	CHECK(rig.c.TooltipText() == "Play");
}

// The live prediction (plan 3 Task 9, fix round 1 of its review): the prediction's chip starts with
// "LIVE \xB7 ", counted with the state words, so that it stays visible however far the bar shortens the
// chip (at 1920 by 1080 and at 1280 by 720, with a short and with the longest chip text); its tooltip
// names the mode ahead of the chip's own text; the menu's entry is "Prediction: live" (set by the bar).
// In the frozen prediction nothing on the bar says LIVE, a chip that shows its whole text has no
// tooltip, and the entry is "Prediction: frozen".
static bool LogStartsWith(const SDrawLog& log, const std::string& prefix, std::string* out_text = 0)
{
	for (size_t i = 0; i < log.texts.size(); ++i)
		if (log.texts[i].text.compare(0, prefix.size(), prefix) == 0) { if (out_text) *out_text = log.texts[i].text; return true; }
	return false;
}

static void topbar_shows_the_live_prediction()
{
	const std::string live = "LIVE \xB7 ";
	SStatusView longest = Status(eStatusPredictedTo);
	longest.tick = 123456; longest.reason = "the wait for the gate near the generator never resolves on this route";
	longest.verify = eVerifyDiffers; longest.verify_tick = 123456;
	const SStatusView statuses[2] = { Status(eStatusPredicted), longest };
	const float sizes[2][2] = { { 1920, 1080 }, { 1280, 720 } };
	for (int s = 0; s < 2; ++s)
		for (int k = 0; k < 2; ++k)
		{
			const float w = sizes[s][0], h = sizes[s][1], scale = GameScale(h, 1);
			ResetPanelState();
			SRig rig;
			rig.model.status = statuses[k];
			SDrawLog log;
			STopBarRects t = TopBarFrame(rig, log, &g_atlas, w, h, scale);
			CHECK(!LogStartsWith(log, live));
			CHECK(PanelState().menu_prediction == "Prediction: frozen");
			std::string chip; Color color; EIcon icon;
			PredictionChipText(statuses[k], chip, color, icon);
			const float x = (t.prediction.x0 + t.prediction.x1) * 0.5f, y = (t.prediction.y0 + t.prediction.y1) * 0.5f;
			if (k == 0)
			{
				TopBarFrame(rig, log, &g_atlas, w, h, scale, x, y, 2);
				TopBarFrame(rig, log, &g_atlas, w, h, scale, x, y, 3);
				CHECK(rig.c.TooltipText().empty());
			}
			rig.model.SetLivePrediction(true);
			t = TopBarFrame(rig, log, &g_atlas, w, h, scale, 5, 500, 4);
			const float lx = (t.prediction.x0 + t.prediction.x1) * 0.5f, ly = (t.prediction.y0 + t.prediction.y1) * 0.5f;
			TopBarFrame(rig, log, &g_atlas, w, h, scale, lx, ly, 5);
			t = TopBarFrame(rig, log, &g_atlas, w, h, scale, lx, ly, 6);
			std::string shown;
			CHECK(LogStartsWith(log, live + (k == 0 ? std::string("PREDICTED") : std::string("PREDICTED to tick 123456")), &shown));
			if (k == 0) { CHECK(shown == live + chip); }
			CHECK(Width(t.prediction) > 0 && t.prediction.x1 <= t.verification.x0);
			CHECK(rig.c.TooltipText() == "Prediction: live  \xB7  " + chip);
			CHECK(PanelState().menu_prediction == "Prediction: live");
		}
}

// What the bar shortened has its full text in a tooltip: the speed number, Snap and Camera as icons.
static void topbar_shortened_widgets_have_tooltips()
{
	const float w = 800, h = 600, scale = GameScale(h, 1);
	const SAtlas* atlas = RealAtlas(scale) ? RealAtlas(scale) : &g_atlas;
	struct STip { SRect STopBarRects::* rect; const char* tip; };
	const STip tips[] = { { &STopBarRects::speed, "Play speed 1x" }, { &STopBarRects::snap, "Snap: path" }, { &STopBarRects::camera, "Camera: free" } };
	for (int k = 0; k < 3; ++k)
	{
		ResetPanelState();
		SRig rig;
		LongestRig(rig);
		SDrawLog log;
		const STopBarRects t = TopBarFrame(rig, log, atlas, w, h, scale);
		const SRect r = t.*tips[k].rect;
		if (Empty(r)) continue;                                  // left out: the menu has it (topbar_left_out_actions_are_in_the_menu)
		const float x = (r.x0 + r.x1) * 0.5f, y = (r.y0 + r.y1) * 0.5f;
		TopBarFrame(rig, log, atlas, w, h, scale, x, y, 2);
		TopBarFrame(rig, log, atlas, w, h, scale, x, y, 3);
		CHECK(rig.c.TooltipText() == tips[k].tip);
		if (rig.c.TooltipText() != tips[k].tip) printf("  ... got \"%s\" for \"%s\"\n", rig.c.TooltipText().c_str(), tips[k].tip);
	}
}

// The toast band at 1024 by 768 with the inspector shown: never over a panel while there is room,
// at least kToastMinW wide, and a toast shows its words, not only an ellipsis.
static void toasts_band_is_readable()
{
	for (int u = 1; u < 4; ++u)
	{
		const float w = 1024, h = 768, scale = GameScale(h, kUiScales[u]);
		SViewState view; DefaultViewState(view);
		SPanelRects r; LayoutPanels(w, h, scale, view, true, r);
		CHECK(!Empty(r.inspector) && !Empty(r.outline));
		CHECK(Width(r.toasts) >= Snap(kToastMinW * scale) && Inside(r.toasts, w, h) && !Overlap(r.toasts, r.top_bar) && !Overlap(r.toasts, r.timeline) && !Overlap(r.toasts, r.palette));
		if (Width(r.world) >= Snap(kToastMinW * scale)) CHECK(!Overlap(r.toasts, r.outline) && !Overlap(r.toasts, r.inspector) && BoxInside(r.toasts, r.world));
		const SAtlas* atlas = RealAtlas(scale) ? RealAtlas(scale) : &g_atlas;
		ResetPanelState();
		SRig rig;
		SDrawLog log;
		rig.c.Overlay().SetLog(&log);
		const std::string text = "Cannot save: the script file is read-only";
		rig.model.PushToast(text, 3);
		for (int frame = 0; frame < 2; ++frame)
		{
			SInput in = ScaledInput(5, 5, 10 + frame, w, h, scale);
			rig.c.BeginFrame(in, atlas);
			{ SFrameContext f = rig.Frame(); ToastLayer(f, r.toasts, in.time); }
			rig.c.EndFrame();
		}
		bool readable = false;
		for (size_t i = 0; i < log.texts.size(); ++i)
			if (ShownAs(log.texts[i].text, text) && log.texts[i].text.size() >= 12 && BoxInside(log.texts[i].ink, r.toasts)) readable = true;
		CHECK(readable);
		if (!readable) printf("  ... at interface scale %g: band %g wide, world %g\n", kUiScales[u], Width(r.toasts), Width(r.world));
	}
}

// A drag's text held back (Task 18 of plan 2): one chip says that the path waits for the drag's end and
// the verification chip is not shown; with the run the two chips come back.
static void topbar_held_drag_shows_one_chip()
{
	ResetPanelState();
	SRig rig;
	rig.model.status = Status(eStatusPredicted);
	rig.model.status.verify = eVerifyVerified;
	rig.model.status.held = true;
	SDrawLog log;
	STopBarRects t = TopBarFrame(rig, log, &g_atlas, 1920, 1080, 1);
	const SRect bar = MakeRect(0, 0, 1920, TopBarHeight(1));
	CHECK(!Empty(t.prediction) && Empty(t.verification));
	CHECK(FindTextIn(log, "WAITS FOR THE DRAG'S END", t.prediction) != 0);
	CHECK(FindTextIn(log, "VERIFIED", bar) == 0 && FindTextIn(log, "PREDICTED", bar) == 0);
	rig.model.status.held = false;
	SDrawLog after;
	t = TopBarFrame(rig, after, &g_atlas, 1920, 1080, 1, 5, 500, 2);
	CHECK(!Empty(t.prediction) && !Empty(t.verification));
	CHECK(FindTextIn(after, "PREDICTED", t.prediction) != 0 && FindTextIn(after, "VERIFIED", t.verification) != 0);
}

// At full size the bar shows every text of the mockup in its widget.
static void topbar_shows_its_texts()
{
	ResetPanelState();
	SRig rig;
	rig.model.status = Status(eStatusPredicted);
	rig.model.Seek(412);
	SDrawLog log;
	STopBarRects t = TopBarFrame(rig, log, &g_atlas, 2560, 1440, 1);
	CHECK(FindTextIn(log, "bar_route_a", t.name) != 0);
	CHECK(FindTextIn(log, "l05_bar", t.name) != 0);
	CHECK(FindTextIn(log, "tick 412", t.tick) != 0);
	CHECK(FindTextIn(log, "4.120 s", t.tick) != 0);
	CHECK(FindTextIn(log, "10 ms tick \xB7 x1 \xB7 early start", t.tick) != 0);
	CHECK(FindTextIn(log, "1x", t.speed) != 0);
	CHECK(FindTextIn(log, "PREDICTED", t.prediction) != 0);
	CHECK(FindTextIn(log, "NOT VERIFIED", t.verification) != 0);
	CHECK(TextStartingIn(log, "Snap: ", t.snap) != 0);
	CHECK(TextStartingIn(log, "Camera: ", t.camera) != 0);
	CHECK(FindTextIn(log, "Verify", t.verify) != 0 && FindTextIn(log, "Verify", t.verify)->color == kText);
	CHECK(CountFills(log, kVerified, t.verify) == 0);                   // Verify is an action, quiet as Save: green is a state colour
	CHECK(FindTextIn(log, "Save", t.save) != 0 && FindTextIn(log, "Save", t.save)->color == kText);
	// The chips show the texts of chip_texts, whole where there is room.
	const char* const words[] = { "SIMULATING 37 %", "PREDICTED to tick 402: wait never resolves", "PREDICTED, unvouched from tick 250", "STALE: script changed",
		"SIMULATING 37 %", "SIMULATING 37 %" };
	SStatusView s[6] = { Status(eStatusSimulating), Status(eStatusPredictedTo), Status(eStatusPredicted), Status(eStatusStale), Status(eStatusSimulating), Status(eStatusSimulating) };
	s[1].tick = 402; s[1].reason = "wait never resolves"; s[2].unvouched_from = 250; s[3].reason = "script changed";
	s[0].verify = eVerifyVerified; s[1].verify = eVerifyVerifiedAlone; s[2].verify = eVerifyVerifiedStored; s[3].verify = eVerifyDiffers; s[3].verify_tick = 777;
	s[4].verify = eVerifyVerifiedLockstepOnly; s[5].verify = eVerifyVerifiedStoredLockstepOnly;
	const char* const verified[] = { "VERIFIED", "VERIFIED (alone)", "VERIFIED (stored)", "DIFFERS at tick 777", "VERIFIED (lockstep only)", "VERIFIED (lockstep only)" };
	for (int i = 0; i < 6; ++i)
	{
		rig.model.status = s[i];
		t = TopBarFrame(rig, log, &g_atlas, 2560, 1440, 1, 5, 500, 2 + i);
		CHECK(FindTextIn(log, words[i], t.prediction) != 0);
		CHECK(FindTextIn(log, verified[i], t.verification) != 0);
	}
	// The early start off: the read-out says which start is in force.
	rig.model.status = Status(eStatusPredicted);
	rig.model.normal_start = true;
	t = TopBarFrame(rig, log, &g_atlas, 2560, 1440, 1, 5, 500, 9);
	CHECK(FindTextIn(log, "10 ms tick \xB7 x1 \xB7 normal start", t.tick) != 0);
	// The tick length in use, in steps (spec 11.5).
	rig.model.info_lockstep = 2;
	t = TopBarFrame(rig, log, &g_atlas, 2560, 1440, 1, 5, 500, 10);
	CHECK(FindTextIn(log, "20 ms tick \xB7 x2 \xB7 normal start", t.tick) != 0);
}

// The model's warnings (spec 7.7, 11.5): no chip without one; one chip in the warning colour with
// the first warning and "+N" for the others; every warning in its tooltip; at 1280 by 720 the chip
// is cut to fit and keeps its count, inside the bar and clear of its neighbours.
static void topbar_shows_the_warnings()
{
	const Color ink = WithAlpha(Mix(kWarning, kWhite, kChipInkMix), 1.f);
	{
		ResetPanelState();
		SRig rig;
		rig.model.status = Status(eStatusPredicted);
		SDrawLog log;
		const STopBarRects t = TopBarFrame(rig, log, &g_atlas, 2560, 1440, 1);
		CHECK(Empty(t.warning));
	}
	{
		ResetPanelState();
		SRig rig;
		rig.model.status = Status(eStatusPredicted);
		rig.model.info_warnings.push_back("also autostarts: bar_route_b");
		SDrawLog log;
		const STopBarRects t = TopBarFrame(rig, log, &g_atlas, 2560, 1440, 1);
		CHECK(!Empty(t.warning) && t.warning.x0 >= t.verification.x1);
		const STextRun* run = FindTextIn(log, "also autostarts: bar_route_b", t.warning);
		CHECK(run != 0 && run->color == ink);
		CHECK(CountFills(log, WithAlpha(kWarning, kChipFill), t.warning) > 0);
		const float x = (t.warning.x0 + t.warning.x1) * 0.5f, y = (t.warning.y0 + t.warning.y1) * 0.5f;
		TopBarFrame(rig, log, &g_atlas, 2560, 1440, 1, x, y, 2);
		TopBarFrame(rig, log, &g_atlas, 2560, 1440, 1, x, y, 3);
		CHECK(rig.c.TooltipText() == "also autostarts: bar_route_b");
	}
	const char* const three[] = { "also autostarts: bar_route_b, bar_route_c", "tick length 2: the strafebot is exact only at tick length 1", "a third warning" };
	const std::string all = std::string(three[0]) + "  \xB7  " + three[1] + "  \xB7  " + three[2];
	const float sizes[2][2] = { { 2560, 1440 }, { 1280, 720 } };
	for (int k = 0; k < 2; ++k)
	{
		const float w = sizes[k][0], h = sizes[k][1], scale = GameScale(h, 1);
		ResetPanelState();
		SRig rig;
		rig.model.status = Status(eStatusPredicted);
		for (int i = 0; i < 3; ++i) rig.model.info_warnings.push_back(three[i]);
		SDrawLog log;
		const STopBarRects t = TopBarFrame(rig, log, &g_atlas, w, h, scale);
		CHECK(!Empty(t.warning));
		if (Empty(t.warning)) continue;
		const SRect bar = MakeRect(0, 0, w, TopBarHeight(scale));
		CHECK(Inside(t.warning, w, h) && t.warning.y0 >= bar.y0 && t.warning.y1 <= bar.y1);
		CHECK(t.warning.x0 >= t.verification.x1 && t.warning.x1 <= t.snap.x0);
		const STextRun* run = TextStartingIn(log, k == 0 ? three[0] : "al", t.warning);
		CHECK(run != 0);
		if (!run) continue;
		const std::string shown = run->text;
		CHECK(shown.size() > 3 && shown.compare(shown.size() - 3, 3, " +2") == 0);
		if (k == 0) CHECK(shown == std::string(three[0]) + " +2");
		else CHECK(shown.find(widgets_detail::kEllipsis) != std::string::npos);
		// A cut chip leaves no room over: between it and the right side there is only the bar's gap.
		if (shown.find(widgets_detail::kEllipsis) != std::string::npos)
		{
			const float spare = t.snap.x0 - t.warning.x1 - Snap(kTopBarGap * scale);
			CHECK(spare < 2.f);
			if (spare >= 2.f) printf("  ... %g px left over beside the cut warning at %gx%g\n", spare, w, h);
		}
		const float x = (t.warning.x0 + t.warning.x1) * 0.5f, y = (t.warning.y0 + t.warning.y1) * 0.5f;
		TopBarFrame(rig, log, &g_atlas, w, h, scale, x, y, 2);
		TopBarFrame(rig, log, &g_atlas, w, h, scale, x, y, 3);
		CHECK(rig.c.TooltipText() == all);
		if (rig.c.TooltipText() != all) printf("  ... tooltip \"%s\"\n", rig.c.TooltipText().c_str());
	}
	// The tick length in use stays in sight in the read-out beside a warning (spec 11.5): in the small
	// text, or as "x2" alone where the small text has gone to the tooltip.
	const float sights[2][2] = { { 1920, 1080 }, { 1280, 720 } };
	for (int k = 0; k < 2; ++k)
	{
		const float w = sights[k][0], h = sights[k][1], scale = GameScale(h, 1);
		ResetPanelState();
		SRig rig;
		rig.model.status = Status(eStatusPredicted);
		rig.model.info_lockstep = 2;
		rig.model.info_warnings.push_back(three[1]);
		rig.model.info_warnings.push_back("also autostarts: bar_route_b");
		SDrawLog log;
		const STopBarRects t = TopBarFrame(rig, log, &g_atlas, w, h, scale);
		CHECK(!Empty(t.warning) && t.tick_seconds);
		const bool in_sight = t.tick_detail ? TextStartingIn(log, "20 ms tick \xB7 x2", t.tick) != 0 : FindTextIn(log, "x2", t.tick) != 0;
		CHECK(in_sight);
		if (!in_sight) printf("  ... no tick length at %gx%g (small text %d)\n", w, h, (int)t.tick_detail);
		// A cut warning leaves no room over beside it.
		const STextRun* run = TextStartingIn(log, "", t.warning);
		if (run && std::string(run->text).find(widgets_detail::kEllipsis) != std::string::npos)
		{
			const float spare = t.snap.x0 - t.warning.x1 - Snap(kTopBarGap * scale);
			CHECK(spare < 2.f);
			if (spare >= 2.f) printf("  ... %g px left over beside the cut warning at %gx%g\n", spare, w, h);
		}
	}
}

// The dot of unsaved changes, the loop's tint and the disabled Save.
static void topbar_markers()
{
	ResetPanelState();
	SDrawLog log;
	{
		SRig rig;
		STopBarRects t = TopBarFrame(rig, log, &g_atlas, 1920, 1080, 1);
		CHECK(CountFills(log, kCatKeys, t.name) == 0);                      // saved: no dot
		CHECK(CountFills(log, WithAlpha(kAccent, kChipFill), t.loop) == 0);
		MakeDirty(rig.model);
		rig.view.loop_selection = true;
		t = TopBarFrame(rig, log, &g_atlas, 1920, 1080, 1, 5, 500, 2);
		CHECK(CountFills(log, kCatKeys, t.name) == 1);                      // the amber dot of unsaved changes
		CHECK(CountFills(log, WithAlpha(kAccent, kChipFill), t.loop) == 1); // the loop is tinted while it is on
		CHECK(FindTextIn(log, "Save", t.save) && FindTextIn(log, "Save", t.save)->color == kText);
	}
	{
		SRig rig("this is not a script");
		CHECK(rig.model.Document().read_only);
		STopBarRects t = TopBarFrame(rig, log, &g_atlas, 1920, 1080, 1);
		CHECK(FindTextIn(log, "Save", t.save) && FindTextIn(log, "Save", t.save)->color == kTextOff);
		const SRect bar = MakeRect(0, 0, 1920, 44);
		CHECK(ClickTopBar(rig, bar, 1920, 1080, &STopBarRects::save) == eTopNone);     // a read-only script cannot be saved
	}
}

// Undo and redo after an edit report their actions.
static void topbar_undo_and_redo_after_an_edit()
{
	ResetPanelState();
	SRig rig;
	const SRect bar = MakeRect(0, 0, 1920, 44);
	MakeDirty(rig.model);
	CHECK(rig.model.CanUndo() && !rig.model.CanRedo());
	CHECK(ClickTopBar(rig, bar, 1920, 1080, &STopBarRects::undo) == eTopUndo);
	CHECK(ClickTopBar(rig, bar, 1920, 1080, &STopBarRects::redo) == eTopNone);
	CHECK(rig.model.Undo() && rig.model.CanRedo());
	CHECK(ClickTopBar(rig, bar, 1920, 1080, &STopBarRects::redo) == eTopRedo);
}

// A chip keeps its id while its text changes (SIMULATING n %), and asks for no tooltip that only
// repeats it.
static void topbar_chips_keep_their_ids()
{
	ResetPanelState();
	SRig rig;
	rig.model.status = Status(eStatusSimulating);
	SDrawLog log;
	STopBarRects t = TopBarFrame(rig, log, &g_atlas, 1920, 1080, 1);
	const float x = (t.prediction.x0 + t.prediction.x1) * 0.5f, y = (t.prediction.y0 + t.prediction.y1) * 0.5f;
	TopBarFrame(rig, log, &g_atlas, 1920, 1080, 1, x, y, 2);
	const Id first = rig.c.HotId();
	rig.model.status.simulated_percent = 38;
	TopBarFrame(rig, log, &g_atlas, 1920, 1080, 1, x, y, 3);
	CHECK(first != 0 && rig.c.HotId() == first);
	CHECK(rig.c.TooltipText().empty());                                    // "SIMULATING 38 %" is all there is to say
}

// A quick click (press and release in one frame) on the menu button while the menu is open closes it.
static void topbar_quick_click_on_the_menu_button_closes_the_menu()
{
	ResetPanelState();
	SRig rig;
	const SRect bar = MakeRect(0, 0, 1920, 44);
	STopBarRects t;
	rig.c.BeginFrame(MakeInput(5, 500, 0), &g_atlas);
	{ SFrameContext f = rig.Frame(); TopBarLayout(f, bar, t); }
	rig.c.EndFrame();
	const float x = (t.menu.x0 + t.menu.x1) * 0.5f, y = (t.menu.y0 + t.menu.y1) * 0.5f;
	rig.view.menu_open = true;
	bool reopened = false;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(x, y, 1 + frame * 0.1);
		if (frame == 1) { Press(in); Release(in); }
		rig.c.BeginFrame(in, &g_atlas);
		SFrameContext f = rig.Frame();
		if (TopBar(f, bar) == eTopMenu) reopened = true;
		MainMenuPopup(f);
		rig.c.EndFrame();
	}
	CHECK(!reopened && !rig.view.menu_open);
}

// The menu keeps a gap to the screen's right edge however wide its items make it.
static void main_menu_keeps_its_gap()
{
	ResetPanelState();
	SRig rig;
	SDrawLog log;
	rig.c.Overlay().SetLog(&log);
	rig.view.menu_open = true;
	SInput in = SizedInput(5, 500, 1, 1280, 720);
	rig.c.BeginFrame(in, &g_atlas);
	{ SFrameContext f = rig.Frame(); MainMenuPopup(f); }
	rig.c.EndFrame();
	bool found = false;
	for (size_t i = 0; i < log.fills.size(); ++i)
		if (log.fills[i].color == kMenuFill) { found = true; CHECK(log.fills[i].bounds.x1 <= 1280 - Snap(kGap * DrawScale(720, 1))); }
	CHECK(found);
	CHECK(FindTextContaining(log, "Save and exit to browser") != 0);
	CHECK(FindTextContaining(log, "Clear script (keep start)") != 0);
}

// The rows show their number from 1, the title and detail of BuildNodeViews, the tick (or "missed"
// in the error colour), and the category dot.
static void outline_rows_show_their_texts()
{
	ResetPanelState();
	SRig rig;
	rig.nodes[5].reached = false; rig.nodes[5].tick = -1;
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	int from, to;
	rig.c.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
	{ SFrameContext f = rig.Frame(); OutlinePanel(f, OutlineRect(), from, to); }
	rig.c.EndFrame();
	const SRect panel = OutlineRect();
	for (size_t i = 0; i < rig.nodes.size(); ++i)
	{
		const SNodeView& nv = rig.nodes[i];
		const SRect row = { panel.x0 + kOutlinePadX, kOutlineRows0 + kOutlineStep * i, panel.x1 - kOutlinePadX, kOutlineRows0 + kOutlineStep * i + 44 };
		char number[16]; snprintf(number, sizeof(number), "%d", (int)i + 1);
		const STextRun* index = FindTextIn(log, number, row);
		CHECK(index != 0);
		std::string title, detail;
		Utf8ToCp1251(nv.title, title); Utf8ToCp1251(nv.detail, detail);
		bool has_title = false, has_detail = detail.empty();
		for (size_t k = 0; k < log.texts.size(); ++k)
		{
			const STextRun& run = log.texts[k];
			if (!TextInside(run, row)) continue;
			if (run.font == eFontBody && ShownAs(run.text, title)) has_title = true;
			if (!detail.empty() && run.font == eFontSmall && ShownAs(run.text, detail) && run.text.size() > 3) has_detail = true;
		}
		CHECK(has_title && has_detail);
		char tick[16]; snprintf(tick, sizeof(tick), "%d", nv.tick);
		const STextRun* t = FindTextIn(log, nv.reached ? tick : "missed", row);
		CHECK(t != 0);
		if (t) CHECK(nv.reached ? t->color != kError : t->color == kError);
		if (t && index) CHECK(index->ink.x1 < t->ink.x0);
		CHECK(CountFills(log, nv.color, MakeRect(row.x0, row.y0, 26, 44)) >= 1);   // the category dot at the row's left
	}
	CHECK(FindTextIn(log, "1", MakeRect(panel.x0, kOutlineRows0, Width(panel), 44)) != 0 && FindTextIn(log, "Start", MakeRect(panel.x0, kOutlineRows0, Width(panel), 44)) != 0);
	CHECK(FindTextIn(log, "0", MakeRect(panel.x0, kOutlineRows0, Width(panel), 44)) != 0);
}

// While the simulation runs, a row the front has not reached yet says so in the dim colour; "missed"
// in the error colour is for a path that stands (fix round 3 of plan 1 Task 12, P15).
static void outline_rows_not_reached_while_simulating()
{
	ResetPanelState();
	SRig rig;
	rig.nodes[5].reached = false; rig.nodes[5].tick = -1;
	rig.model.status.status = eStatusSimulating;
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	int from, to;
	rig.c.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
	{ SFrameContext f = rig.Frame(); OutlinePanel(f, OutlineRect(), from, to); }
	rig.c.EndFrame();
	const SRect panel = OutlineRect();
	const SRect row = { panel.x0 + kOutlinePadX, kOutlineRows0 + kOutlineStep * 5, panel.x1 - kOutlinePadX, kOutlineRows0 + kOutlineStep * 5 + 44 };
	const STextRun* t = FindTextIn(log, "not yet", row);
	CHECK(t != 0);
	if (t) CHECK(t->color != kError);
	CHECK(FindTextIn(log, "missed", panel) == 0);
}

// The selected row is found by its node, not by its place in the list.
static void outline_selection_by_node()
{
	ResetPanelState();
	SRig rig;
	std::vector<SNodeView> rows = rig.nodes;
	for (size_t i = 0; i < rows.size(); ++i) rows[i].node = 100 + (int)i;
	rig.nodes = rows;
	rig.view.selected_nodes.push_back(103);
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	int from, to;
	rig.c.BeginFrame(MakeInput(5, 5, 0), &g_atlas);
	{ SFrameContext f = rig.Frame(); OutlinePanel(f, OutlineRect(), from, to); }
	rig.c.EndFrame();
	const SRect panel = OutlineRect();
	const SRect row3 = { panel.x0, kOutlineRows0 + kOutlineStep * 3, panel.x1, kOutlineRows0 + kOutlineStep * 3 + 44 };
	CHECK(CountFills(log, kRowSelected, row3) == 1);
	CHECK(CountFills(log, kRowSelected, panel) == 1);
}

// With more rows than fit, the rows end before the scroll thumb, and from row 100 on the number
// keeps clear of the title (1280 by 720).
static void outline_columns_with_many_rows()
{
	ResetPanelState();
	SRig rig;
	std::vector<SNodeView> base = rig.nodes;
	rig.nodes.clear();
	for (int i = 0; i < 120; ++i) { SNodeView v = base[i % base.size()]; v.node = i + 1; rig.nodes.push_back(v); }
	const float w = 1280, h = 720, scale = DrawScale(h, 1);
	SViewState v; DefaultViewState(v);
	SPanelRects rects; LayoutPanels(w, h, scale, v, true, rects);
	const SRect panel = rects.outline;
	SDrawLog log;
	rig.c.Draw().SetLog(&log);
	int from, to;
	for (int frame = 0; frame < 2; ++frame)
	{
		SInput in = SizedInput(panel.x0 + 50, panel.y0 + 100, frame, w, h);
		if (frame == 0) in.wheel = -1000;                                  // to the end of the list
		rig.c.BeginFrame(in, &g_atlas);
		{ SFrameContext f = rig.Frame(); OutlinePanel(f, panel, from, to); }
		rig.c.EndFrame();
	}
	const float thumb_x0 = panel.x1 - Snap(kOutlinePadX * scale) - Snap(kScrollBarW * scale) - Snap(kScrollTrackRight * scale);
	int numbers = 0;
	for (size_t i = 0; i < log.texts.size(); ++i)
	{
		const STextRun& run = log.texts[i];
		if (run.ink.y1 <= panel.y0 + Snap((kOutlinePadY + kOutlineCaptionH) * scale)) continue;   // the caption
		CHECK(run.ink.x1 <= thumb_x0 - 1);
		const bool digits = !run.text.empty() && run.text.find_first_not_of("0123456789") == std::string::npos;
		if (!digits || run.ink.x0 > (panel.x0 + panel.x1) * 0.5f) continue;
		const int number = atoi(run.text.c_str());
		if (number < 100) continue;
		++numbers;
		for (size_t k = 0; k < log.texts.size(); ++k)
		{
			const STextRun& title = log.texts[k];
			if (title.font != eFontBody || title.ink.y1 < run.ink.y0 - 12 || title.ink.y0 > run.ink.y1 + 12) continue;
			CHECK(run.ink.x1 + 2 <= title.ink.x0);
		}
	}
	CHECK(numbers > 5);
}

// A drag released outside the panel, or cancelled with Esc, does not reorder; Esc is no click either.
static void outline_drag_cancels()
{
	ResetPanelState();
	SRig rig;
	int from = 0, to = 0;
	int clicked = -2;
	for (int frame = 0; frame < 5; ++frame)
	{
		SInput in = MakeInput(frame < 3 ? 100.f : 600.f, frame < 3 ? RowY(3) : RowY(7), 1 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame >= 2 && frame <= 3) Hold(in);
		if (frame == 4) Release(in);
		clicked = OutlineFrame(rig, in, from, to);
	}
	CHECK(from == -1 && to == -1 && clicked == -1);
	for (int frame = 0; frame < 6; ++frame)
	{
		SInput in = MakeInput(100, frame < 3 ? RowY(3) : RowY(7), 2 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame >= 2 && frame <= 4) Hold(in);
		if (frame == 3) Key(in, eKeyEscape);
		if (frame == 5) Release(in);
		clicked = OutlineFrame(rig, in, from, to);
		CHECK(from == -1 && to == -1);
	}
	CHECK(clicked == -1);
	// The next drag works again.
	DragRow(rig, 3, kOutlineRows0 + kOutlineStep * 7 - 2, from, to);
	CHECK(from == rig.nodes[3].node && to == rig.nodes[6].node);
}

// Toasts: the dot has the colour of the toast's kind; an error survives the trimming to kToastMax.
static void toasts_dots_and_errors_kept()
{
	ResetPanelState();
	SRig rig;
	SDrawLog log;
	rig.c.Overlay().SetLog(&log);
	rig.model.PushToast("info", 0); rig.model.PushToast("done", 1); rig.model.PushToast("careful", 2); rig.model.PushToast("failed", 3);
	ToastsShown(rig, 10.0);
	ToastsShown(rig, 11.0);
	CHECK(CountFills(log, kAccent, MakeRect(0, 0, 1920, 1080)) == 1 && CountFills(log, kVerified, MakeRect(0, 0, 1920, 1080)) == 1);
	CHECK(CountFills(log, kWarning, MakeRect(0, 0, 1920, 1080)) == 1 && CountFills(log, kError, MakeRect(0, 0, 1920, 1080)) == 1);
	ResetPanelState();
	rig.model.PushToast("Cannot save", 3);
	for (int i = 0; i < 7; ++i) rig.model.PushToast("Toast", 0);
	ToastsShown(rig, 20.0);
	bool error_kept = false;
	for (size_t i = 0; i < PanelState().toast_texts.size(); ++i) if (PanelState().toast_texts[i] == "Cannot save") error_kept = true;
	CHECK(error_kept && (int)PanelState().toast_texts.size() == kToastMax);
}

// ---------------------------------------------------------------------------------------------
// Front-end polish 1
// ---------------------------------------------------------------------------------------------
// A wide field whose text is cut by the field itself (not by a scroll view) is reported.
static void cut_text_check_sees_a_cut_wide_field()
{
	CContext c;
	SDrawLog log;
	c.Draw().SetLog(&log);
	const SRect panel = MakeRect(100, 100, 340, 400);
	c.BeginFrame(MakeInput(5, 5, 1), &g_atlas);
	Panel(c, panel);
	c.Draw().PushClip(MakeRect(116, 120, 300, 30));          // a field across the panel, narrower than its text
	c.Draw().Text(eFontBody, 116, 124, kText, "a text that is much longer than the field it is drawn in, cut by it");
	c.Draw().PopClip();
	c.EndFrame();
	c.Draw().SetLog(0);
	int failures = 0;
	CheckPanelWidgets(log, panel, SRect(), "a cut wide field", c.Toolkit().scroll_views, &failures);
	CHECK(failures > 0);
	// The same text cut by a scroll view's edge is scrolled out and not reported.
	failures = 0;
	std::vector<SRect> views(1, MakeRect(116, 120, 300, 30));
	log.texts.clear(); log.fills.clear();
	c.Draw().SetLog(&log);
	c.BeginFrame(MakeInput(5, 5, 2), &g_atlas);
	c.Draw().PushClip(MakeRect(116, 120, 300, 30));
	c.Draw().Text(eFontBody, 116, 140, kText, "half out");
	c.Draw().PopClip();
	c.EndFrame();
	c.Draw().SetLog(0);
	CheckPanelWidgets(log, panel, SRect(), "scrolled out", views, &failures);
	CHECK(failures == 0);
}

// Figures of one width: the read-out's note stands at the same x at ticks 0, 412 and 560.
static void topbar_readout_stands_still()
{
	const SAtlas* atlas = RealAtlas(1) ? RealAtlas(1) : &g_atlas;
	float xs[3] = { 0, 0, 0 };
	const unsigned ticks[3] = { 0, 412, 560 };
	for (int k = 0; k < 3; ++k)
	{
		ResetPanelState();
		SRig rig;
		rig.model.status = Status(eStatusPredicted);
		rig.model.Seek(ticks[k]);
		SDrawLog log;
		const STopBarRects t = TopBarFrame(rig, log, atlas, 1920, 1080, 1);
		const STextRun* note = FindTextIn(log, "10 ms tick \xB7 x1 \xB7 early start", t.tick);
		CHECK(note != 0);
		if (note) xs[k] = note->x;
	}
	CHECK(xs[0] == xs[1] && xs[1] == xs[2]);
	if (xs[0] != xs[1] || xs[1] != xs[2]) printf("  ... the note at %g, %g, %g\n", xs[0], xs[1], xs[2]);
}

// The outline scrolled by the wheel: a click selects the row under the pointer, a drag moves the row
// under the pointer to the place under the pointer.
static void outline_click_and_drag_when_scrolled()
{
	ResetPanelState();
	std::string text = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\n\r\n[script_event]\r\nyaw(0); +forward\r\n";
	for (int k = 0; k < 40; ++k) text += "waitPH(5)\r\n";
	SRig rig(text);
	CHECK(rig.nodes.size() == 41);
	int from = 0, to = 0;
	{ SInput in = MakeInput(100, 400, 0.5); in.wheel = -1; OutlineFrame(rig, in, from, to); }      // one notch: kScrollStepPx down
	OutlineFrame(rig, MakeInput(100, 400, 0.6), from, to);
	const float scroll = kScrollStepPx;
	const int under = (int)((RowY(4) + scroll - kOutlineRows0) / kOutlineStep);               // the row under the pointer
	CHECK(under == 5);
	int result = -2;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = MakeInput(100, RowY(4), 0.7 + frame * 0.1);
		if (frame == 1) Press(in);
		if (frame == 2) Hold(in);
		if (frame == 3) Release(in);
		result = OutlineFrame(rig, in, from, to);
	}
	CHECK(result == rig.nodes[under].node);
	// Dropped between rows 8 and 9 of the list (as the scrolled outline shows them): after row 8.
	DragRow(rig, 4, kOutlineRows0 + kOutlineStep * 9 - 2 - scroll, from, to);
	CHECK(from == rig.nodes[under].node && to == rig.nodes[8].node);
}

// The transport and the speed chip left out of the bar: their menu entries do what the buttons do.
// Read-only: the menu's Save is dimmed and does nothing.
static EMenuAction ClickMenuEntry(SRig& rig, const SAtlas* atlas, float w, float h, float scale, const char* name, Color* out_color, double t0)
{
	SDrawLog menu_log;
	BarAndMenuFrame(rig, menu_log, atlas, ScaledInput(5, h - 5, t0, w, h, scale));
	const STextRun* entry = MenuEntry(menu_log, name);
	if (!entry) { printf("  ... no menu entry %s\n", name); return (EMenuAction)-1; }
	if (out_color) *out_color = entry->color;
	const float x = entry->x + entry->w * 0.5f, y = entry->y + entry->h * 0.5f;
	EMenuAction got = eMenuNone;
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in = ScaledInput(x, y, t0 + 0.1 + frame * 0.1, w, h, scale);
		if (frame == 1) Press(in);
		if (frame == 2) Hold(in);
		if (frame == 3) Release(in);
		SDrawLog ignored;
		const EMenuAction a = BarAndMenuFrame(rig, ignored, atlas, in);
		if (frame == 3) got = a;
	}
	return got;
}

static void menu_stands_in_for_transport_speed_and_save()
{
	// A bar so narrow that it leaves the transport and the speed chip out (the menu button stays last).
	float w = 0, h = 0, scale = 0;
	for (int k = 0; k < 60 && w == 0; ++k)                         // narrower and narrower bars at 1080
		{
			ResetPanelState();
			SRig rig;
			LongestRig(rig);
			SDrawLog log;
			const float sw = 640.f - 10.f * k, sh = 1080, sc = 1;
			const STopBarRects t = TopBarFrame(rig, log, &g_atlas, sw, sh, sc);
			if (Empty(t.to_start) && Empty(t.step_back) && Empty(t.play) && Empty(t.step_forward) && Empty(t.to_end) && Empty(t.speed)) { w = sw; h = sh; scale = sc; }
		}
	CHECK(w > 0);
	if (w == 0) return;
	printf("  (transport and speed left out at %g by %g, draw scale %g)\n", w, h, scale);
	const char* const entries[6] = { "To start", "Step back", "Play", "Step forward", "To end", "Play speed: " };
	const EMenuAction wants[6] = { eMenuToStart, eMenuStepBack, eMenuPlayPause, eMenuStepForward, eMenuToEnd, eMenuCycleSpeed };
	for (int k = 0; k < 6; ++k)
	{
		ResetPanelState();
		SRig rig;
		LongestRig(rig);
		SDrawLog log;
		TopBarFrame(rig, log, &g_atlas, w, h, scale);
		const EMenuAction got = ClickMenuEntry(rig, &g_atlas, w, h, scale, entries[k], 0, 2 + k);
		CHECK(got == wants[k]);
		if (got != wants[k]) printf("  ... %s gave %d\n", entries[k], (int)got);
	}
	ResetPanelState();
	SRig rig;
	LongestRig(rig);
	rig.model.SetReadOnly("open in another editor");
	SDrawLog log;
	TopBarFrame(rig, log, &g_atlas, w, h, scale);
	Color color = 0;
	const EMenuAction got = ClickMenuEntry(rig, &g_atlas, w, h, scale, "Save", &color, 10);
	CHECK(color == kTextOff);
	CHECK(got == eMenuNone);
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("layout_reference", layout_reference);
	run("layout_720_no_overlap", layout_720_no_overlap);
	run("layout_hidden_panels_free_the_world", layout_hidden_panels_free_the_world);
	run("chip_texts", chip_texts);
	run("speed_chip_cycles", speed_chip_cycles);
	run("utf8_to_cp1251", utf8_to_cp1251);
	run("topbar_fits_720", topbar_fits_720);
	run("topbar_shortens_chips_with_a_tooltip", topbar_shortens_chips_with_a_tooltip);
	run("topbar_held_drag_shows_one_chip", topbar_held_drag_shows_one_chip);
	run("topbar_click_returns_action", topbar_click_returns_action);
	run("topbar_shows_a_live_run", topbar_shows_a_live_run);
	run("topbar_shows_the_live_prediction", topbar_shows_the_live_prediction);
	run("topbar_menu_press_that_closed_the_menu_does_not_reopen_it", topbar_menu_press_that_closed_the_menu_does_not_reopen_it);
	run("outline_caption_button_sets_the_script_text_flag", outline_caption_button_sets_the_script_text_flag);
	run("outline_click_selects", outline_click_selects);
	run("outline_drag_reorders", outline_drag_reorders);
	run("outline_row_texts_and_markers", outline_row_texts_and_markers);
	run("main_menu_returns_the_item", main_menu_returns_the_item);
	run("main_menu_offers_the_save_over", main_menu_offers_the_save_over);
	run("toasts_last_three_seconds_errors_six", toasts_last_three_seconds_errors_six);
	run("toasts_widget_per_toast_duration", toasts_widget_per_toast_duration);
	run("topbar_never_overlaps", topbar_never_overlaps);
	run("topbar_left_out_actions_are_in_the_menu", topbar_left_out_actions_are_in_the_menu);
	run("topbar_shortened_widgets_have_tooltips", topbar_shortened_widgets_have_tooltips);
	run("toasts_band_is_readable", toasts_band_is_readable);
	run("topbar_shows_its_texts", topbar_shows_its_texts);
	run("topbar_shows_the_warnings", topbar_shows_the_warnings);
	run("cut_text_check_sees_a_cut_wide_field", cut_text_check_sees_a_cut_wide_field);
	run("topbar_readout_stands_still", topbar_readout_stands_still);
	run("outline_click_and_drag_when_scrolled", outline_click_and_drag_when_scrolled);
	run("menu_stands_in_for_transport_speed_and_save", menu_stands_in_for_transport_speed_and_save);
	run("topbar_markers", topbar_markers);
	run("topbar_undo_and_redo_after_an_edit", topbar_undo_and_redo_after_an_edit);
	run("topbar_chips_keep_their_ids", topbar_chips_keep_their_ids);
	run("topbar_quick_click_on_the_menu_button_closes_the_menu", topbar_quick_click_on_the_menu_button_closes_the_menu);
	run("main_menu_keeps_its_gap", main_menu_keeps_its_gap);
	run("outline_rows_show_their_texts", outline_rows_show_their_texts);
	run("outline_rows_not_reached_while_simulating", outline_rows_not_reached_while_simulating);
	run("outline_selection_by_node", outline_selection_by_node);
	run("outline_columns_with_many_rows", outline_columns_with_many_rows);
	run("outline_drag_cancels", outline_drag_cancels);
	run("toasts_dots_and_errors_kept", toasts_dots_and_errors_kept);
	return finish();
}
