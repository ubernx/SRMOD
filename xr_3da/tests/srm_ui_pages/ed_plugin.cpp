// Preview pages of the docked panel of a plug-in (xrGame/srm_demo/ed/SrmEdPlugin): the sample plug-in in the editor over
// the stub model, each of its pages, the wide panel, a demo that it refuses, and the help with its key.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../plugin_sample/plugin_sample.c"
#include "../srm_ui_preview.h"
#include "../srm_ui_soft.h"
#include "ed_marks.h"
#include "xrGame/srm_demo/ed/SrmEdShell.h"
#include "xrGame/srm_demo/ed/SrmEdGizmo.h"
#include "xrGame/srm_demo/ed/SrmEdStubModel.h"

using namespace srm_preview;
using namespace srmd::ed;

static void PluginLog(const char*) {}
static const SEdPluginSystem kPluginSystem = { PluginLog, PluginLog };

struct SPluginPage
{
	SCanvas& c;
	CStubModel m;
	CEdShell shell;
	SEdFrameIn in;
	SEdFrameOut out;
	double time;
	float x, y;

	SPluginPage(SCanvas& canvas, const wchar_t* path) : c(canvas), time(1), x(-1), y(-1)
	{
		shell.SetAtlas(c.atlas);
		StubStage(shell, m, "keys");
		SrmPluginDemo demo = {};
		demo.size = sizeof(demo); demo.path = path; demo.game_folder = demo.policy_folder = L"";
		demo.length_us = 60 * 1000000;
		shell.PluginOpen(srm_editor_plugin(SRM_PLUGIN_VERSION), demo, kPluginSystem);
		Frame();
	}
	~SPluginPage() { shell.PluginClose(); }
	void Frame(int button = 0)                                      // 1 pressed, 2 let go
	{
		memset(&in, 0, sizeof(in));
		in.ui.mouse_x = x; in.ui.mouse_y = y; in.ui.mouse_valid = x >= 0;
		in.ui.down[0] = in.ui.pressed[0] = button == 1; in.ui.released[0] = button == 2;
		time += 1 / 60.0;
		in.ui.time = time;
		in.width = (float)c.width; in.height = (float)c.height; in.ui_scale = 1; in.render_aspect = 16.f / 9; in.real_dt = 1.f / 60;
		shell.Frame(in, out);
	}
	// The middle of the text on the screen.
	void Click(const char* text)
	{
		SDrawLog log;
		shell.Ui().Draw().SetLog(&log);
		Frame();
		shell.Ui().Draw().SetLog(0);
		for (size_t i = 0; i < log.texts.size(); ++i)
			if (log.texts[i].text == text) { x = log.texts[i].x + log.texts[i].w * 0.5f; y = log.texts[i].y + log.texts[i].h * 0.5f; }
		Frame(); Frame(1); Frame(2); Frame();
	}
	void Draw(bool pointer, int frames = 600)
	{
		if (!pointer) x = y = -1;
		for (int i = 0; i < frames; ++i) Frame();                      // the animations have ended
		srmui::CWorldDrawList scene;
		StubScene(m, shell.State().play.t_us, shell.State().view.active != eViewFirst, scene);
		SEdViewProj vp;
		EdViewProjOf(out.camera, in.width, in.height, kEdNear, kEdFar, vp);
		srmui::SMat4 view, proj;
		memcpy(view.m, vp.view, sizeof(view.m)); memcpy(proj.m, vp.proj, sizeof(proj.m));
		const srmui::SMat4 both = srmui::Mul(view, proj);
		SSoftWorld pic;
		SoftWorldBegin(pic, c.width, c.height, kStubSky);
		SoftWorldPass(pic, scene, false, both, true);
		SoftEdMarks(pic, out, shell.Rects().world, both, 1);
		SoftWorldResolve(pic, c.width, c.height, c.pixels);
		SoftDraw(*out.ui, *c.atlas, c.width, c.height, c.pixels);
		SoftDraw(shell.OverlayList(), *c.atlas, c.width, c.height, c.pixels);
	}
};

SRM_PREVIEW_PAGE(ed_plugin_rows)    { SPluginPage p(c, L"a.srdm"); p.Click("Row 7"); p.Draw(true); }
SRM_PREVIEW_PAGE(ed_plugin_text)    { SPluginPage p(c, L"a.srdm"); p.Click("Text"); p.Click("Show line 120"); p.Draw(false); }
SRM_PREVIEW_PAGE(ed_plugin_widgets) { SPluginPage p(c, L"a.srdm"); p.Click("Widgets"); p.Draw(false); }
SRM_PREVIEW_PAGE(ed_plugin_wide)    { SPluginPage p(c, L"a.srdm"); p.Click("Wide"); p.Draw(false); }
SRM_PREVIEW_PAGE(ed_plugin_refused) { SPluginPage p(c, L"refuse.srdm"); p.Draw(false); }
SRM_PREVIEW_PAGE(ed_plugin_message)
{
	SPluginPage p(c, L"a.srdm");
	p.Click("Widgets"); p.Click("Wide");
	SEdMessage message;
	message.text = "Not saved: 01020304_run is there and another program holds it"; message.kind = 1;
	p.shell.Ctx().messages.push_back(message);
	p.Click("Message");
	p.Draw(false, 60);
}
SRM_PREVIEW_PAGE(ed_plugin_help)    { SPluginPage p(c, L"a.srdm"); p.shell.State().dialog = eDialogHelp; p.Draw(false); }
