// Preview pages of the demo editor's time line and transport bar (spec H.10.7), over the fake take of 43 minutes:
//   ed_timeline        the whole take: empty project, all lanes with the film scale, hover text, ghost playhead, the tail
//   ed_timeline_drag   closer: 10 seconds, a key drag, a range edge drag, a speed key under the pointer, the folded gap
// Every picture is a panel of its own that gets a few frames of synthetic input; the commands it emits are not run, except
// the selection and what a drag does to the project.
#define _CRT_SECURE_NO_WARNINGS
#include <string>
#include <vector>
#include "../srm_ui_preview.h"
#include "../srm_ui_soft.h"
#include "../srm_ed_fake_model.h"
#include "xrGame/srm_ui/SrmUiWidgets.h"
#include "xrGame/srm_demo/ed/SrmEdTimeline.h"

using namespace srm_preview;
using namespace srmd::ed;

namespace {

const int64_t kMs = 1000, kSecond = 1000000;

struct SStage
{
	SCanvas& c;
	CFakeModel m;
	SEdState s;
	SEdProject p;
	CContext ui;
	SRect bar, line;                        // the bar has no area: not drawn
	double time;

	SStage(SCanvas& canvas, float y_reference, bool with_bar) : c(canvas), s(), p(), time(10)
	{
		const float side = c.P(kGap), gap = c.P(4);
		bar = MakeRect(side, c.P(y_reference), (float)c.width - side * 2, with_bar ? c.P(32) : 0);
		line = MakeRect(side, with_bar ? bar.y1 + gap : bar.y0, Width(bar), c.P(190));
		s.play.speed = 1; s.play.direction = 1; s.play.t_us = 751416 * kMs;
	}
	void Shot(const char* name, int kind, int64_t t_in, int64_t t_out, int keys = 0)
	{
		srmui::SCamShot shot = {};
		shot.path = srmui::CamDefaultPath();
		strncpy_s(shot.name, name, _TRUNCATE);
		shot.kind = kind; shot.t_in = shot.t_first = t_in; shot.t_out = t_out;
		for (int i = 0; i < keys; ++i)
		{
			srmui::SCamKey key = srmui::CamDefaultKey();
			const int64_t uneven = (i % 3 == 1 && i + 1 < keys) ? (t_out - t_in) / (keys * 4) : 0;
			key.t_us = (t_out - t_in) * i / (keys - 1) + uneven;
			shot.path.key.push_back(key);
		}
		p.shots.push_back(shot);
	}
	void Range(const char* name, int64_t t_in, int64_t t_out)
	{
		SEdRange range = {};
		strncpy_s(range.name, name, _TRUNCATE);
		range.t_in = t_in; range.t_out = t_out;
		p.ranges.push_back(range);
	}
	void Speed(int64_t t_us, float v) { const srmui::SSpeedKey key = { t_us, v }; p.speed.push_back(key); }
	void Project()
	{
		Shot("fly over", srmui::eShotPath, 130 * kSecond, 390 * kSecond, 5);
		Shot("bridge", srmui::eShotThird, 420 * kSecond, 600 * kSecond);
		Shot("to the Garbage", srmui::eShotPath, 830 * kSecond, 1250 * kSecond, 7);
		Shot("chase", srmui::eShotFollow, 1740 * kSecond, 1800 * kSecond);
		Shot("as recorded", srmui::eShotFirst, 1830 * kSecond, 2100 * kSecond);
		Shot("stand still", srmui::eShotFreeze, 2300 * kSecond, 2480 * kSecond);
		Range("teaser", 130 * kSecond, 600 * kSecond);
		Range("r2", 1830 * kSecond, 2480 * kSecond);
	}
	float X(int64_t t_us) const { return EdTimelineX(s, CEdTimeAxis(m), t_us); }
	void View(int64_t t0_us, int64_t t1_us) { EdTimelineShow(s, CEdTimeAxis(m), t0_us, t1_us); }
	// Reference pixels below the panel's top.
	float Y(float reference) const { return line.y0 + reference * c.scale; }

	void Frame(float x, float y, bool down, bool pressed)
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.mouse_x = x; in.mouse_y = y; in.mouse_valid = x >= 0; in.time = time += 1;
		in.screen_w = (float)c.width; in.screen_h = (float)c.height; in.scale = c.scale;
		in.down[0] = down; in.pressed[0] = pressed;
		std::vector<SEdLane> lanes;
		std::vector<SEdCmd> cmds;
		EdTimelineBuild(s, p, m, lanes);
		ui.BeginFrame(in, c.atlas);
		if (Height(bar) > 0) EdTransportBar(ui, bar, s, cmds);
		EdTimelinePanel(ui, line, lanes, p, m, s, cmds);
		Tooltips(ui);
		ui.EndFrame();
		for (size_t i = 0; i < cmds.size(); ++i)
		{
			const SEdCmd& cmd = cmds[i];
			if (cmd.id == CMD_SHOT_SELECT) { s.sel = SEdSelection(); s.sel.kind = eSelShot; s.sel.shot = cmd.i; }
			else if (cmd.id == CMD_KEY_SELECT) { s.sel.kind = eSelKeys; s.sel.keys.assign(1, cmd.i); }
			else if (cmd.id == CMD_SELECT) { s.sel = SEdSelection(); s.sel.kind = (int)cmd.f[0]; s.sel.index = cmd.i; }
			else if (cmd.id == CMD_RANGE_IN) p.ranges[cmd.i].t_in = cmd.t;
			else if (cmd.id == CMD_RANGE_OUT) p.ranges[cmd.i].t_out = cmd.t;
			else if (cmd.id == CMD_KEY_NUDGE && s.sel.kind == eSelKeys) srmui::CamShiftKeys(p.shots[s.sel.shot].path, s.sel.keys[0], s.sel.keys[0], cmd.t);
		}
	}
	void Settle() { Frame(-1, -1, false, false); }                       // the map has its sides after the first frame
	void Show(float x = -1, float y = -1) { Frame(x, y, false, false); Frame(x, y, false, false); Draw(); }
	void Drag(float x0, float y0, float x1, float y1)
	{
		Frame(x0, y0, false, false);
		Frame(x0, y0, true, true);
		Frame(x0, y0, true, false);
		Frame(x1, y1, true, false);
		Frame(x1, y1, true, false);
		Draw();
	}
	void Draw()
	{
		SoftDraw(ui.Draw(), *c.atlas, c.width, c.height, c.pixels);
		SoftDraw(ui.Overlay(), *c.atlas, c.width, c.height, c.pixels);
	}
};

void Backdrop(SCanvas& c)
{
	c.pixels.assign((size_t)c.width * c.height, 0xFF5E6873);
}

}   // namespace

SRM_PREVIEW_PAGE(ed_timeline)
{
	Backdrop(c);
	{
		SStage s(c, 8, true);                                        // a demo just opened; a level that is not here
		s.m.segments[7].installed = false; s.m.segments[5].installed = false;
		s.s.play.t_us = 0;
		s.Show();
	}
	{
		SStage s(c, 246, true);                                      // everything, playing backwards at half speed, looping
		s.Project();
		s.Speed(700 * kSecond, 1); s.Speed(760 * kSecond, 0.25f); s.Speed(900 * kSecond, 0.25f); s.Speed(960 * kSecond, 1); s.Speed(1900 * kSecond, 1); s.Speed(2000 * kSecond, 4);
		s.s.sel.kind = eSelKeys; s.s.sel.shot = 2; s.s.sel.keys.push_back(2); s.s.sel.keys.push_back(3);
		s.s.play.playing = true; s.s.play.direction = -1; s.s.play.speed = 0.5f; s.s.play.loop = true;
		s.Show();
	}
	{
		SStage s(c, 484, false);                                     // the text of an event
		s.Project();
		s.Settle();
		s.Show(s.X(402300 * kMs), s.Y(42));
	}
	{
		SStage s(c, 684, false);                                     // the ghost playhead
		s.Project();
		s.Settle();
		s.Drag(s.X(1100 * kSecond), s.Y(15), s.X(1320 * kSecond), s.Y(60));
	}
	{
		SStage s(c, 884, false);                                     // the unsealed tail, a shot selected
		s.Project();
		s.s.sel.kind = eSelShot; s.s.sel.shot = 5;
		s.s.play.t_us = 2522 * kSecond;
		s.Settle();
		s.View(2450 * kSecond, 2596 * kSecond);
		s.Show(s.X(2586 * kSecond), s.Y(42));
	}
}

SRM_PREVIEW_PAGE(ed_timeline_drag)
{
	Backdrop(c);
	{
		SStage s(c, 8, true);                                        // ten seconds
		s.Shot("fly over", srmui::eShotPath, 452500 * kMs, 460 * kSecond, 6);
		s.Range("r1", 453 * kSecond, 459500 * kMs);
		s.Speed(454 * kSecond, 1); s.Speed(455 * kSecond, 0.1f); s.Speed(456500 * kMs, 0.1f); s.Speed(458 * kSecond, 2);
		s.s.play.t_us = 456120 * kMs;
		s.Settle();
		s.View(451 * kSecond, 461 * kSecond);
		s.Show(s.bar.x0 + c.P(16) + c.P(28) * 3, s.bar.y0 + c.P(16));
	}
	{
		SStage s(c, 246, false);                                     // a camera key is dragged
		s.Shot("fly over", srmui::eShotPath, 130 * kSecond, 390 * kSecond, 5);
		s.Shot("bridge", srmui::eShotThird, 390 * kSecond, 600 * kSecond);
		s.s.play.t_us = 210 * kSecond;
		s.Settle();
		s.View(100 * kSecond, 450 * kSecond);
		s.Drag(s.X(260 * kSecond), s.Y(67), s.X(288 * kSecond), s.Y(90));
	}
	{
		SStage s(c, 446, false);                                     // the end of a range is dragged
		s.Project();
		s.Speed(200 * kSecond, 1); s.Speed(260 * kSecond, 2);
		s.s.play.t_us = 400 * kSecond;
		s.Settle();
		s.View(100 * kSecond, 760 * kSecond);
		s.Drag(s.X(600 * kSecond), s.Y(135), s.X(655 * kSecond), s.Y(135));
	}
	{
		SStage s(c, 646, false);                                     // a speed key under the pointer, selected
		s.Project();
		s.Speed(1000 * kSecond, 1); s.Speed(1060 * kSecond, 0.25f); s.Speed(1160 * kSecond, 8); s.Speed(1162 * kSecond, 8); s.Speed(1220 * kSecond, 1);
		s.s.sel.kind = eSelSpeed; s.s.sel.index = 1;
		s.s.play.t_us = 1010 * kSecond;
		s.Settle();
		s.View(990 * kSecond, 1240 * kSecond);
		s.Show(s.X(1060 * kSecond), s.Y(98));
	}
	{
		SStage s(c, 846, false);                                     // the folded gap
		s.Project();
		s.s.play.t_us = 1392 * kSecond;
		s.Settle();
		s.View(1370 * kSecond, 1820 * kSecond);
		s.Show(s.X(1700 * kSecond) + 3, s.Y(15));
	}
}
