// Preview pages of the editor's "Export script" dialog: the shell over the fake model, its panel over the
// stand-in backdrop of the panel pages.
//   export_panel      the name step: the level's default name, "A new file" under the field
//   export_overwrite  a file of the default name exists: the warning line under the field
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

void Export(SCanvas& c, const char* page, bool exists)
{
	ResetPanelState(); ResetWorldState();
	CFakeModel model;
	if (exists) model.export_files["l05_bar-export.ltx"] = "old";
	SDriver d(&model, c.atlas, (float)c.width, (float)c.height);
	model.Seek(412);
	d.Idle(80);
	d.Escape();
	const SRect all = MakeRect(0, 0, (float)c.width, (float)c.height);
	float x = 0, y = 0;
	if (!d.TextAt("Export script", all, x, y, true)) { printf("%s: no menu item Export script\n", page); return; }
	d.Click(x, y);
	d.Idle(20);
	printf("%s: export step %d\n", page, d.shell.ExportStep());
	Picture(c, d);
}

}   // namespace

TAS_PREVIEW_PAGE(export_panel) { Export(c, "export_panel", false); }
TAS_PREVIEW_PAGE(export_overwrite) { Export(c, "export_overwrite", true); }
