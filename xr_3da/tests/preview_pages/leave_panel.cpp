// Preview pages of Task 18 of plan 2: the editor shell over the fake model, its panels over the stand-in
// backdrop of the panel pages (no 3D world: these pages judge the panels).
//   leave_panel          an unsaved edit, the menu's "Exit without saving": the question on leaving, a
//                        panel in the middle of the screen over a shade (the play test's P19)
//   leave_panel_main     the same for "Main menu": its question and three buttons
//   topbar_long_chips    a prediction and a verification with long reasons and a warning: the chips
//                        shorten with an ellipsis and the tick read-out keeps its small text (P14)
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include <string>
#include "panels_common.h"
#include "ui/TasEdShell.h"
#include "../tas_shell_driver.h"

namespace {

using namespace tased;
using namespace tas_preview;
using namespace tas_shell;

// The fake model with long chips: the prediction stops at a tick with a long reason, the verification
// differs, and the model warns of a second autostart.
class CLongChipsModel : public CFakeModel {
public:
	virtual void Status(SStatusView& out) const
	{
		CFakeModel::Status(out);
		out.status = eStatusPredictedTo; out.tick = 1874;
		out.reason = "the wait for the gate near the generator never resolves on this route";
		out.verify = eVerifyDiffers; out.verify_tick = 1226;
		out.verify_reason = "the live run left the predicted path at the container";
	}
	virtual void Info(SInfoView& out) const
	{
		CFakeModel::Info(out);
		out.warnings.push_back("also autostarts: bar_route_b");
	}
};

void Picture(SCanvas& c, SDriver& d)
{
	panels_scene::DrawBackdrop(c);
	SoftRender(c.list, *c.atlas, c.width, c.height, kBackdropNone, c.pixels);
	SoftDraw(d.shell.Draw2D(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(d.shell.DrawOverlay(), *c.atlas, c.width, c.height, c.pixels);
}

void Leave(SCanvas& c, const char* item)
{
	ResetPanelState(); ResetWorldState();
	CFakeModel model;
	SDriver d(&model, c.atlas, (float)c.width, (float)c.height);
	model.Seek(412);
	d.Idle(80);
	for (size_t i = 0; i < model.Document().items.size(); ++i)
		if (model.Document().items[i].info.opcode == tasg::opWaitPH)
		{
			model.Apply(MakeEdit(eEditSetValue, (int)i, 0, 0, model.Document().items[i].info.value + 10.f));
			break;
		}
	d.Idle(3);
	d.Escape();
	const SRect all = MakeRect(0, 0, (float)c.width, (float)c.height);
	float x = 0, y = 0;
	if (!d.TextAt(item, all, x, y, true)) { printf("leave_panel: no menu item %s\n", item); return; }
	d.Click(x, y);
	d.MoveTo(c.width * 0.5f, c.height * 0.85f);
	d.Idle(20);
	printf("leave_panel: leave confirm %d\n", d.shell.LeaveConfirm());
	Picture(c, d);
}

void LongChips(SCanvas& c)
{
	ResetPanelState(); ResetWorldState();
	CLongChipsModel model;
	SDriver d(&model, c.atlas, (float)c.width, (float)c.height);
	d.logging = false;
	model.Seek(412);
	d.Idle(80);
	d.MoveTo(c.width * 0.5f, c.height * 0.5f);
	d.Idle(10);
	Picture(c, d);
}

}   // namespace

TAS_PREVIEW_PAGE(leave_panel) { Leave(c, "Exit without saving"); }
TAS_PREVIEW_PAGE(leave_panel_main) { Leave(c, "Main menu"); }
TAS_PREVIEW_PAGE(topbar_long_chips) { LongChips(c); }
