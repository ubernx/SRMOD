// Preview page of the editor's script text window: the shell over the fake model, the window over the
// stand-in backdrop of the panel pages.
//   script_text  the raw text of the demo script in the window, the caret on line 1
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

void Picture(SCanvas& c, SDriver& d)
{
	panels_scene::DrawBackdrop(c);
	SoftRender(c.list, *c.atlas, c.width, c.height, kBackdropNone, c.pixels);
	SoftDraw(d.shell.Draw2D(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(d.shell.DrawOverlay(), *c.atlas, c.width, c.height, c.pixels);
}

}   // namespace

TAS_PREVIEW_PAGE(script_text)
{
	ResetPanelState(); ResetWorldState();
	CFakeModel model;
	SDriver d(&model, c.atlas, (float)c.width, (float)c.height);
	model.Seek(412);
	d.Idle(80);
	const SRect o = d.shell.Rects().outline;
	d.Click(floorf(o.x1 - 20), floorf(o.y0 + 24));
	d.Idle(20);
	printf("script_text: open %d\n", d.shell.ScriptTextOpen() ? 1 : 0);
	Picture(c, d);
}
