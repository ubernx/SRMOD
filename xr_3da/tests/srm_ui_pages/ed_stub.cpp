// Preview pages of the editor over the stub model of the engine layer (P26b1), one per stage of StubStage: what the
// game shows after "srm_demos_test_shell stage <name>", drawn by the software renderer. The scenario srm_demo_shell
// compares the two pixel by pixel.
#include <string.h>
#include "../srm_ui_preview.h"
#include "../srm_ui_soft.h"
#include "ed_marks.h"
#include "xrGame/srm_demo/ed/SrmEdShell.h"
#include "xrGame/srm_demo/ed/SrmEdGizmo.h"
#include "xrGame/srm_demo/ed/SrmEdStubModel.h"

using namespace srm_preview;
using namespace srmd::ed;

static void StubPage(SCanvas& c, const char* stage)
{
	CStubModel m;
	CEdShell shell;
	shell.SetAtlas(c.atlas);
	StubStage(shell, m, stage);
	SEdFrameIn in;
	SEdFrameOut out;
	for (int i = 0; i < 600; ++i)                               // ten seconds: the animations have ended, no toast is left
	{
		memset(&in, 0, sizeof(in));
		in.ui.mouse_x = in.ui.mouse_y = -1;
		in.ui.time = 1 + i / 60.0;
		in.width = (float)c.width; in.height = (float)c.height; in.ui_scale = 1; in.render_aspect = 16.f / 9; in.real_dt = 1.f / 60;
		shell.Frame(in, out);
	}
	srmui::CWorldDrawList scene;
	StubScene(m, shell.State().play.t_us, shell.State().view.active != eViewFirst, scene);
	SEdViewProj vp;
	EdViewProjOf(out.camera, in.width, in.height, kEdNear, kEdFar, vp);
	srmui::SMat4 view, proj;
	memcpy(view.m, vp.view, sizeof(view.m)); memcpy(proj.m, vp.proj, sizeof(proj.m));
	const srmui::SMat4 both = srmui::Mul(view, proj);
	SSoftWorld pic;
	SoftWorldBegin(pic, c.width, c.height, kStubSky);           // one sample per pixel, as the game has
	SoftWorldPass(pic, scene, false, both, true);
	SoftEdMarks(pic, out, shell.Rects().world, both, 1);
	SoftWorldResolve(pic, c.width, c.height, c.pixels);
	SoftDraw(*out.ui, *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(shell.OverlayList(), *c.atlas, c.width, c.height, c.pixels);
}

SRM_PREVIEW_PAGE(ed_stub_start)  { StubPage(c, "start"); }
SRM_PREVIEW_PAGE(ed_stub_keys)   { StubPage(c, "keys"); }
SRM_PREVIEW_PAGE(ed_stub_path)   { StubPage(c, "path"); }
SRM_PREVIEW_PAGE(ed_stub_hidden) { StubPage(c, "hidden"); }
SRM_PREVIEW_PAGE(ed_stub_render) { StubPage(c, "render"); }
SRM_PREVIEW_PAGE(ed_stub_check)  { StubPage(c, "check"); }
SRM_PREVIEW_PAGE(ed_stub_menu)   { StubPage(c, "menu"); }
SRM_PREVIEW_PAGE(ed_stub_help)   { StubPage(c, "help"); }
